/* SPDX-License-Identifier: Apache-2.0 */
/*
 * libril-lumia-pcscf: wrapper around the MSM8974 Qualcomm RIL that fills the
 * P-CSCF list of the data calls.
 *
 * The qcril blob of the MSM8974 Lumias (libril-qc-qmi-1.so) never reads the
 * P-CSCF addresses that the network returns in the PCO: the library has no
 * P-CSCF code at all, and it never calls the dsi_iface_ioctl() of
 * libdsi_netctrl that could fetch them. Android 11 only takes the P-CSCF from
 * the data call response, and some IMS networks (Iliad Italy) have no DNS on
 * the IMS PDN, so a userspace IMS stack (phh IMS) cannot find its proxy.
 *
 * rild loads this library instead of qcril (vendor.rild.libpath). It loads
 * qcril, wraps the request entry point and the completion callbacks, and for
 * every active data call whose P-CSCF field is empty it asks the modem: a QMI
 * WDS client bound to the same rmnet port, with the IP family of the call,
 * reads the runtime settings of the call (P-CSCF server lists, plus the IP
 * address, which must match the one of the call). Everything else goes
 * through untouched.
 *
 * The modem is never asked from the threads that call us. qcril can hold its
 * own locks when it calls us, and libqmi_cci calls into qcril with its locks
 * held, so a QMI call made there can hang rild. The callbacks only fill in
 * the P-CSCFs already known and queue a lookup job. One worker thread does
 * all QMI work, with no lock of ours held, and retries a few times, since the
 * answer can come a little after the call is up. When it learns a P-CSCF it
 * sends rild its own RIL_UNSOL_DATA_CALL_LIST_CHANGED, built from a copy of
 * the last data call list seen (the snapshot) with the P-CSCFs filled in.
 *
 * When an "ims" call comes up without a P-CSCF the modem profile probably
 * does not ask for it in the PCO: vendor.radio.lumia_ims_profile=retry starts
 * lumia-ims-profile, which fixes the profile for the next attempt.
 *
 * persist.vendor.lumia.ril_pcscf=0 turns the lookup off (pure pass-through).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <android/log.h>
#include <sys/system_properties.h>
#define RIL_SHLIB	/* struct RIL_Env, as seen by a vendor RIL */
#include <telephony/ril.h>

#define TAG "LumiaRIL"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)

/* Same path as before, so that TARGET_LD_SHIM_LIBS still matches it. */
#define REAL_RIL_PATH		"/system/vendor/lib/libril-qc-qmi-1.so"
#define QMI_CCI_PATH		"/vendor/lib/libqmi_cci.so"
#define QMI_SERVICES_PATH	"/vendor/lib/libqmiservices.so"

#define PROP_ENABLE		"persist.vendor.lumia.ril_pcscf"
#define PROP_PROFILE		"vendor.radio.lumia_ims_profile"

#define QMI_WDS_GET_RUNTIME_SETTINGS	0x002d
#define QMI_WDS_SET_CLIENT_IP_FAMILY	0x004d

#define TLV_RESULT		0x02
#define TLV_REQUESTED		0x10	/* request: uint32 mask */
#define TLV_IP_FAMILY_PREF	0x01	/* request: uint8 4 or 6 */
#define TLV_IPV4_ADDRESS	0x1e	/* uint32, first octet in the MSB */
#define TLV_PCSCF_USING_PCO	0x22	/* uint8 */
#define TLV_PCSCF_IPV4_LIST	0x23	/* uint8 count, count * uint32 */
#define TLV_IPV6_ADDRESS	0x25	/* 16 bytes, prefix length */
#define TLV_PCSCF_IPV6_LIST	0x2e	/* uint8 count, count * 16 bytes */

#define SETTINGS_IP_ADDRESS	(1u << 8)
#define SETTINGS_PCSCF_PCO	(1u << 10)
#define SETTINGS_PCSCF_LIST	(1u << 11)

#define MAX_INSTANCES		8	/* rmnet0..rmnet7 */

/*
 * QCCI instance ids below 0x80 are IPC router instances; the QMUX (qmuxd)
 * ones are 0x80 + the QMUX connection id (QMI_CLIENT_QMUX_BASE_INSTANCE,
 * qmi_client_instance_defs.h), and QMI_CONN_ID_RMNET_<n> is n. WDS is not
 * served over the IPC router on MSM8974, so instance n times out (-3).
 * libqmi_cci only registers the qmuxd transport for rmnet0 (0x80) and the
 * USB/SMUX/MHI ports at start-up (qmi_cci_target.c); any other rmnet port
 * must be registered with qmi_cci_qmux_xport_register() first.
 */
#define QMUX_BASE_INSTANCE	0x80
#define MAX_PENDING		32
#define MAX_CACHE		8
#define MAX_JOBS		16
#define PCSCF_LEN		384
#define QMI_TIMEOUT_MS		2000

/* When the worker asks the modem, in ms after the call was seen. */
static const unsigned int retry_ms[] = { 0, 1000, 3000, 6000 };
#define TRIES	(sizeof(retry_ms) / sizeof(retry_ms[0]))

typedef void (*request_fn)(int, void *, size_t, RIL_Token, int);
typedef void (*complete_fn)(RIL_Token, RIL_Errno, void *, size_t);
typedef void (*unsol_fn)(int, const void *, size_t, int);
typedef const RIL_RadioFunctions *(*init_fn)(const struct RIL_Env *, int,
					     char **);

typedef int (*qmi_init_fn)(void *, unsigned int, void *, void *, void *,
			   unsigned int, void **);
typedef int (*qmi_raw_fn)(void *, unsigned int, void *, unsigned int, void *,
			  unsigned int, unsigned int *, unsigned int);
typedef int (*qmi_release_fn)(void *);
typedef int (*qmux_register_fn)(unsigned int);

static void *real_handle;
static const struct RIL_Env *rild_env;
static struct RIL_Env wrapped_env;
static const RIL_RadioFunctions *real_funcs;
static RIL_RadioFunctions wrapped_funcs;

/* Requests whose answer we look at, by token. */
struct pending {
	RIL_Token token;
	int request;
	int ims;
	int cid;		/* DEACTIVATE_DATA_CALL */
};

/* P-CSCF of one data call. */
struct cache {
	int used;
	int seen;
	int cid;
	char ifname[16];
	char addresses[128];
	char pcscf[PCSCF_LEN];
	int ims;
	int queued;		/* a lookup job was made for this call */
	int delivered;		/* rild got a list with this P-CSCF */
};

/* A lookup for the worker: the call, as it was when the job was made. */
struct job {
	struct job *next;
	int cid;
	int ims;
	char ifname[16];
	char addresses[128];
	char type[16];
	unsigned int attempt;
	int profile_asked;	/* vendor.radio.lumia_ims_profile set */
	struct timespec start;
	struct timespec due;
};

/*
 * Lock order: deliver_lock, then lock.
 *
 * lock guards everything below it up to the QMI state, and is held only for
 * short work on that data: never across a call into rild, qcril or
 * libqmi_cci, and never across __system_property_set().
 *
 * deliver_lock is held across rild's OnUnsolicitedResponse() for
 * RIL_UNSOL_DATA_CALL_LIST_CHANGED, by qcril's threads and by the worker, so
 * that rild gets the lists in the same order as the snapshot changes. Without
 * it the worker could send an older list after a newer one from qcril, and
 * Android would see a call that is already gone.
 */
static pthread_mutex_t deliver_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t jobs_cond;
static struct pending pending[MAX_PENDING];
static unsigned int pending_next;
static struct cache cache[MAX_CACHE];
static struct job *jobs;
static unsigned int jobs_count;
static int worker_running;
static int last_socket;
/*
 * Last data call list seen, deep v11 copies. Not valid after a list that we
 * could not record (lookup off, unknown layout, out of memory): the worker
 * then sends nothing until the next full list.
 */
static RIL_Data_Call_Response_v11 *snap;
static size_t snap_count;
static int snap_valid = 1;

/* QMI state: only the worker thread touches it. */
static qmi_init_fn qmi_init;
static qmi_raw_fn qmi_send_raw;
static qmi_release_fn qmi_release;
static qmux_register_fn qmux_register;
static int qmux_registered[MAX_INSTANCES];
static void *wds_object;
static int qmi_state;			/* 0 not loaded, 1 ready, -1 failed */
static void *clients[MAX_INSTANCES][2];	/* [port][0 = IPv4, 1 = IPv6] */
static union {
	long long align;
	uint8_t bytes[1024];
} client_params[MAX_INSTANCES][2];
static uint8_t response[2048];
static unsigned int response_len;

static int enabled(void)
{
	char value[PROP_VALUE_MAX] = { 0 };

	__system_property_get(PROP_ENABLE, value);
	return strcmp(value, "0") != 0;
}

static int empty(const char *s)
{
	return !s || !*s;
}

/* Compare a field cut to size - 1 chars with the full string. */
static int same(const char *field, size_t size, const char *s)
{
	return !strncmp(field, s ? s : "", size - 1);
}

static void now(struct timespec *t)
{
	clock_gettime(CLOCK_MONOTONIC, t);
}

static void add_ms(struct timespec *t, unsigned int ms)
{
	t->tv_sec += ms / 1000;
	t->tv_nsec += (long)(ms % 1000) * 1000000;
	if (t->tv_nsec >= 1000000000) {
		t->tv_sec++;
		t->tv_nsec -= 1000000000;
	}
}

static int before(const struct timespec *a, const struct timespec *b)
{
	return a->tv_sec < b->tv_sec ||
	       (a->tv_sec == b->tv_sec && a->tv_nsec < b->tv_nsec);
}

/* ---- QMI (worker thread only) ------------------------------------------- */

static unsigned int le16(const uint8_t *p)
{
	return p[0] | ((unsigned int)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
	return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static const uint8_t *find_tlv(unsigned int tag, unsigned int *len)
{
	unsigned int i = 0;

	while (i + 3 <= response_len) {
		unsigned int n = le16(response + i + 1);

		if (n > response_len - i - 3)
			return NULL;
		if (response[i] == tag) {
			*len = n;
			return response + i + 3;
		}
		i += n + 3;
	}
	return NULL;
}

/* 0 when the transport and the QMI result both succeed; 1 on a QMI error. */
static int qmi_request(void *client, unsigned int msg, const void *data,
		       unsigned int len)
{
	const uint8_t *result;
	unsigned int n;
	int ret;

	response_len = 0;
	ret = qmi_send_raw(client, msg, (void *)data, len, response,
			   sizeof(response), &response_len, QMI_TIMEOUT_MS);
	if (ret) {
		LOGW("QMI 0x%04x: transport error %d", msg, ret);
		return -1;
	}
	result = find_tlv(TLV_RESULT, &n);
	if (!result || n < 4) {
		LOGW("QMI 0x%04x: no result TLV", msg);
		return -1;
	}
	if (le16(result)) {
		LOGI("QMI 0x%04x: error 0x%04x", msg, le16(result + 2));
		return 1;
	}
	return 0;
}

static int qmi_load(void)
{
	void *cci, *services;

	if (qmi_state)
		return qmi_state > 0;
	qmi_state = -1;
	cci = dlopen(QMI_CCI_PATH, RTLD_NOW | RTLD_GLOBAL);
	services = dlopen(QMI_SERVICES_PATH, RTLD_NOW | RTLD_GLOBAL);
	if (!cci || !services) {
		LOGW("cannot load the QMI libraries: %s", dlerror());
		return 0;
	}
	qmi_init = (qmi_init_fn)dlsym(cci, "qmi_client_init_instance");
	qmi_send_raw = (qmi_raw_fn)dlsym(cci, "qmi_client_send_raw_msg_sync");
	qmi_release = (qmi_release_fn)dlsym(cci, "qmi_client_release");
	qmux_register = (qmux_register_fn)dlsym(cci,
					"qmi_cci_qmux_xport_register");
	wds_object = dlsym(services, "wds_qmi_idl_service_object_v01");
	if (!qmi_init || !qmi_send_raw || !qmi_release || !qmux_register ||
	    !wds_object) {
		LOGW("QMI symbols missing");
		return 0;
	}
	qmi_state = 1;
	return 1;
}

/* WDS client on QMI port "instance" (rmnetN), bound to one IP family. */
static void *wds_client(unsigned int instance, int ipv6)
{
	const uint8_t family[] = { TLV_IP_FAMILY_PREF, 1, 0, ipv6 ? 6 : 4 };
	const unsigned int qmux = QMUX_BASE_INSTANCE + instance;
	void **slot = &clients[instance][ipv6];
	int ret;

	if (*slot)
		return *slot;
	/* libqmi_cci registers rmnet0 (0x80) itself: register the others once. */
	if (instance && !qmux_registered[instance]) {
		ret = qmux_register(qmux);
		if (ret) {
			LOGW("QMUX transport 0x%x: error %d", qmux, ret);
			return NULL;
		}
		qmux_registered[instance] = 1;
	}
	memset(&client_params[instance][ipv6], 0,
	       sizeof(client_params[instance][ipv6]));
	ret = qmi_init(wds_object, qmux, NULL, NULL,
		       &client_params[instance][ipv6], QMI_TIMEOUT_MS, slot);
	if (ret) {
		LOGW("WDS client on port %u (instance 0x%x): error %d",
		     instance, qmux, ret);
		*slot = NULL;
		return NULL;
	}
	if (qmi_request(*slot, QMI_WDS_SET_CLIENT_IP_FAMILY, family,
			sizeof(family))) {
		qmi_release(*slot);
		*slot = NULL;
		return NULL;
	}
	return *slot;
}

static void drop_client(unsigned int instance, int ipv6)
{
	if (clients[instance][ipv6])
		qmi_release(clients[instance][ipv6]);
	clients[instance][ipv6] = NULL;
}

static void append(char *out, const char *addr)
{
	size_t n = strlen(out), a = strlen(addr);
	const char *p = out;

	/* skip duplicates */
	while ((p = strstr(p, addr))) {
		if ((p == out || p[-1] == ' ') && (p[a] == ' ' || !p[a]))
			return;
		p += a;
	}
	if (n + a + 2 > PCSCF_LEN)
		return;
	if (n)
		out[n++] = ' ';
	memcpy(out + n, addr, a + 1);
}

/* Does the first address of the call (without "/prefix") equal addr? */
static int call_has_address(const char *addresses, const char *addr)
{
	const char *p = addresses;
	size_t a = strlen(addr);

	while (p && *p) {
		while (*p == ' ')
			p++;
		if (!strncasecmp(p, addr, a) &&
		    (p[a] == '/' || p[a] == ' ' || !p[a]))
			return 1;
		p = strchr(p, ' ');
	}
	return 0;
}

/*
 * Ask the modem for the P-CSCF of the call on rmnet<instance>, IP family
 * ipv6 or IPv4. Appends to out. Returns 1 if the WDS client looks at the same
 * call (same IP address), 0 otherwise.
 */
static int query_family(unsigned int instance, int ipv6,
			const char *addresses, char *out)
{
	const uint32_t mask = SETTINGS_IP_ADDRESS | SETTINGS_PCSCF_PCO |
			      SETTINGS_PCSCF_LIST;
	const uint8_t req[] = { TLV_REQUESTED, 4, 0, mask & 0xff,
				(mask >> 8) & 0xff, (mask >> 16) & 0xff,
				mask >> 24 };
	char addr[INET6_ADDRSTRLEN];
	const uint8_t *v;
	unsigned int n, i;
	void *client;
	int ret;

	client = wds_client(instance, ipv6);
	if (!client)
		return 0;
	ret = qmi_request(client, QMI_WDS_GET_RUNTIME_SETTINGS, req,
			  sizeof(req));
	if (ret < 0)
		drop_client(instance, ipv6);
	if (ret)
		return 0;

	/* The client must see the call of this ifname, not another one. */
	addr[0] = 0;
	if (ipv6 && (v = find_tlv(TLV_IPV6_ADDRESS, &n)) && n >= 16)
		inet_ntop(AF_INET6, v, addr, sizeof(addr));
	else if (!ipv6 && (v = find_tlv(TLV_IPV4_ADDRESS, &n)) && n >= 4) {
		uint32_t a = le32(v);

		snprintf(addr, sizeof(addr), "%u.%u.%u.%u", a >> 24,
			 (a >> 16) & 0xff, (a >> 8) & 0xff, a & 0xff);
	}
	if (!addr[0] || !call_has_address(addresses, addr)) {
		LOGW("port %u IPv%d: runtime settings of another call, ignored",
		     instance, ipv6 ? 6 : 4);
		return 0;
	}

	if ((v = find_tlv(TLV_PCSCF_USING_PCO, &n)) && n >= 1)
		LOGI("port %u IPv%d: P-CSCF requested in the PCO: %u",
		     instance, ipv6 ? 6 : 4, v[0]);
	if ((v = find_tlv(TLV_PCSCF_IPV4_LIST, &n)) && n >= 1 &&
	    n == 1 + 4u * v[0]) {
		for (i = 0; i < v[0]; i++) {
			uint32_t a = le32(v + 1 + 4 * i);

			snprintf(addr, sizeof(addr), "%u.%u.%u.%u", a >> 24,
				 (a >> 16) & 0xff, (a >> 8) & 0xff, a & 0xff);
			if (a)
				append(out, addr);
		}
	}
	if ((v = find_tlv(TLV_PCSCF_IPV6_LIST, &n)) && n >= 1 &&
	    n == 1 + 16u * v[0]) {
		static const uint8_t zero[16];

		for (i = 0; i < v[0]; i++) {
			if (!memcmp(v + 1 + 16 * i, zero, 16))
				continue;
			inet_ntop(AF_INET6, v + 1 + 16 * i, addr, sizeof(addr));
			append(out, addr);
		}
	} else if (v) {
		LOGW("port %u: unexpected P-CSCF IPv6 list (%u bytes)",
		     instance, n);
	}
	return 1;
}

static int port_of(const char *ifname, unsigned int *instance)
{
	char *end;
	unsigned long n;

	if (strncmp(ifname, "rmnet", 5) || ifname[5] < '0' || ifname[5] > '9')
		return 0;
	n = strtoul(ifname + 5, &end, 10);
	if (*end || n >= MAX_INSTANCES)
		return 0;
	*instance = n;
	return 1;
}

static void lookup(const struct job *j, char *out)
{
	unsigned int instance;
	int v4, v6;

	out[0] = 0;
	if (!port_of(j->ifname, &instance) || !qmi_load())
		return;
	/* "IPV6" or "IPV4V6" ("IPV4V6" does not contain "IPV6") */
	v6 = strcasestr(j->type, "V6") != NULL;
	v4 = !v6 || !strcasecmp(j->type, "IPV4V6");
	if (v6)
		query_family(instance, 1, j->addresses, out);
	if (v4)
		query_family(instance, 0, j->addresses, out);
}

/* ---- data call lists ---------------------------------------------------- */

static size_t record_size(size_t len, int *version)
{
	if (len % sizeof(RIL_Data_Call_Response_v11) == 0) {
		*version = 11;
		return sizeof(RIL_Data_Call_Response_v11);
	}
	if (len % sizeof(RIL_Data_Call_Response_v9) == 0) {
		*version = 9;
		return sizeof(RIL_Data_Call_Response_v9);
	}
	if (len % sizeof(RIL_Data_Call_Response_v6) == 0) {
		*version = 6;
		return sizeof(RIL_Data_Call_Response_v6);
	}
	return 0;
}

static void to_v11(const void *list, int version, size_t i,
		   RIL_Data_Call_Response_v11 *d)
{
	memset(d, 0, sizeof(*d));
	if (version == 11) {
		*d = ((const RIL_Data_Call_Response_v11 *)list)[i];
	} else if (version == 9) {
		const RIL_Data_Call_Response_v9 *s =
			&((const RIL_Data_Call_Response_v9 *)list)[i];

		d->status = s->status;
		d->suggestedRetryTime = s->suggestedRetryTime;
		d->cid = s->cid;
		d->active = s->active;
		d->type = s->type;
		d->ifname = s->ifname;
		d->addresses = s->addresses;
		d->dnses = s->dnses;
		d->gateways = s->gateways;
		d->pcscf = s->pcscf;
	} else {
		const RIL_Data_Call_Response_v6 *s =
			&((const RIL_Data_Call_Response_v6 *)list)[i];

		d->status = s->status;
		d->suggestedRetryTime = s->suggestedRetryTime;
		d->cid = s->cid;
		d->active = s->active;
		d->type = s->type;
		d->ifname = s->ifname;
		d->addresses = s->addresses;
		d->dnses = s->dnses;
		d->gateways = s->gateways;
	}
}

static int live_call(const RIL_Data_Call_Response_v11 *call)
{
	return !call->status && call->active && !empty(call->ifname) &&
	       !empty(call->addresses);
}

static void free_call(RIL_Data_Call_Response_v11 *c)
{
	free(c->type);
	free(c->ifname);
	free(c->addresses);
	free(c->dnses);
	free(c->gateways);
	free(c->pcscf);
	memset(c, 0, sizeof(*c));
}

static void free_calls(RIL_Data_Call_Response_v11 *calls, size_t count)
{
	size_t i;

	if (!calls)
		return;
	for (i = 0; i < count; i++)
		free_call(&calls[i]);
	free(calls);
}

static int dup_field(char **dst, const char *src)
{
	if (!src)
		return 0;
	*dst = strdup(src);
	return *dst ? 0 : -1;
}

/* Deep copy of one call. -1 when out of memory, with nothing allocated. */
static int copy_call(RIL_Data_Call_Response_v11 *d,
		     const RIL_Data_Call_Response_v11 *s)
{
	*d = *s;
	d->type = d->ifname = d->addresses = NULL;
	d->dnses = d->gateways = d->pcscf = NULL;
	if (dup_field(&d->type, s->type) ||
	    dup_field(&d->ifname, s->ifname) ||
	    dup_field(&d->addresses, s->addresses) ||
	    dup_field(&d->dnses, s->dnses) ||
	    dup_field(&d->gateways, s->gateways) ||
	    dup_field(&d->pcscf, s->pcscf)) {
		free_call(d);
		return -1;
	}
	return 0;
}

/* Called with lock held. */
static struct cache *cache_get(int cid, const char *ifname,
			       const char *addresses, int create)
{
	struct cache *free_slot = NULL, *c;
	int i;

	for (i = 0; i < MAX_CACHE; i++) {
		c = &cache[i];
		if (!c->used) {
			if (!free_slot)
				free_slot = c;
			continue;
		}
		if (c->cid == cid &&
		    same(c->ifname, sizeof(c->ifname), ifname) &&
		    same(c->addresses, sizeof(c->addresses), addresses))
			return c;
	}
	if (!create)
		return NULL;
	if (!free_slot)
		free_slot = &cache[(unsigned int)cid % MAX_CACHE];
	memset(free_slot, 0, sizeof(*free_slot));
	free_slot->used = 1;
	free_slot->cid = cid;
	snprintf(free_slot->ifname, sizeof(free_slot->ifname), "%s", ifname);
	snprintf(free_slot->addresses, sizeof(free_slot->addresses), "%s",
		 addresses);
	return free_slot;
}

/* Called with lock held. Is the call of the job still up? */
static int snapshot_has(const struct job *j)
{
	size_t i;

	if (!snap_valid)
		return 0;
	for (i = 0; i < snap_count; i++)
		if (snap[i].cid == j->cid && live_call(&snap[i]) &&
		    same(j->ifname, sizeof(j->ifname), snap[i].ifname) &&
		    same(j->addresses, sizeof(j->addresses),
			 snap[i].addresses))
			return 1;
	return 0;
}

static void snapshot_invalidate(void)
{
	pthread_mutex_lock(&lock);
	snap_valid = 0;
	pthread_mutex_unlock(&lock);
}

/*
 * Called with lock held. Puts the live calls of copy into the snapshot by
 * cid; what it replaces ends up in copy, for the caller to free.
 */
static void snapshot_merge(RIL_Data_Call_Response_v11 *copy, size_t count)
{
	RIL_Data_Call_Response_v11 tmp, *grown;
	size_t i, k;

	for (i = 0; i < count; i++) {
		if (!live_call(&copy[i]))
			continue;
		for (k = 0; k < snap_count; k++)
			if (snap[k].cid == copy[i].cid)
				break;
		if (k < snap_count) {
			tmp = snap[k];
			snap[k] = copy[i];
			copy[i] = tmp;
			continue;
		}
		grown = realloc(snap, (snap_count + 1) * sizeof(*snap));
		if (!grown) {
			snap_valid = 0;
			continue;
		}
		snap = grown;
		snap[snap_count++] = copy[i];
		memset(&copy[i], 0, sizeof(copy[i]));
	}
}

/* After a successful DEACTIVATE_DATA_CALL: the call is gone. */
static void snapshot_remove(int cid)
{
	size_t i = 0;

	pthread_mutex_lock(&lock);
	while (i < snap_count) {
		if (snap[i].cid != cid) {
			i++;
			continue;
		}
		free_call(&snap[i]);
		snap[i] = snap[--snap_count];
	}
	pthread_mutex_unlock(&lock);
}

static struct job *new_job(const RIL_Data_Call_Response_v11 *call, int ims)
{
	struct job *j = calloc(1, sizeof(*j));

	if (!j)
		return NULL;
	j->cid = call->cid;
	j->ims = ims;
	snprintf(j->ifname, sizeof(j->ifname), "%s", call->ifname);
	snprintf(j->addresses, sizeof(j->addresses), "%s", call->addresses);
	snprintf(j->type, sizeof(j->type), "%s", call->type ? call->type : "");
	now(&j->start);
	j->due = j->start;
	return j;
}

/*
 * Hand new jobs to the worker. Called after the list went to rild, so that
 * the worker never sends a call that rild has not seen yet.
 */
static void queue_jobs(struct job *list)
{
	unsigned int dropped = 0;
	struct job *j;
	struct cache *c;

	if (!list)
		return;
	pthread_mutex_lock(&lock);
	while ((j = list)) {
		list = j->next;
		if (jobs_count >= MAX_JOBS) {
			c = cache_get(j->cid, j->ifname, j->addresses, 0);
			if (c)
				c->queued = 0;	/* the next list tries again */
			free(j);
			dropped++;
			continue;
		}
		j->next = jobs;
		jobs = j;
		jobs_count++;
	}
	pthread_cond_signal(&jobs_cond);
	pthread_mutex_unlock(&lock);
	if (dropped)
		LOGW("lookup queue full, %u lookups dropped", dropped);
}

enum { LIST_FULL, LIST_SETUP };

/*
 * A data call list from qcril on its way to rild: the answer to
 * SETUP_DATA_CALL (kind LIST_SETUP, one new call) or a complete list
 * (LIST_FULL: calls that are not in it are forgotten). Records it in the
 * snapshot, fills in the P-CSCFs already known and makes a lookup job for
 * each live call without one. Never waits for the modem.
 *
 * Returns a malloc'ed v11 list (and its length, and *strings to free with
 * it) to forward instead of the original, or NULL when nothing changed. The
 * jobs go to *new_jobs, for queue_jobs().
 */
static RIL_Data_Call_Response_v11 *process_list(const void *list, size_t len,
						int kind, int ims,
						size_t *out_len,
						char ***strings,
						struct job **new_jobs)
{
	RIL_Data_Call_Response_v11 *out = NULL, *copy = NULL, *old = NULL;
	size_t count = 0, old_count = 0, size, i;
	int version = 11, changed = 0, ok = 1;
	struct cache *c;
	struct job *j;

	*strings = NULL;
	*new_jobs = NULL;
	if (!enabled()) {
		snapshot_invalidate();
		return NULL;
	}
	if (list && len) {
		size = record_size(len, &version);
		if (!size) {
			LOGW("data call list of %zu bytes: unknown layout", len);
			snapshot_invalidate();
			return NULL;
		}
		count = len / size;
	}
	if (count) {
		out = calloc(count, sizeof(*out));
		copy = calloc(count, sizeof(*copy));
		*strings = calloc(count, sizeof(char *));
		ok = out && copy && *strings;
		for (i = 0; ok && i < count; i++) {
			to_v11(list, version, i, &out[i]);
			if (copy_call(&copy[i], &out[i]))
				ok = 0;
		}
		if (!ok) {
			LOGW("out of memory, data call list passed as is");
			free(out);
			free(*strings);
			*strings = NULL;
			free_calls(copy, count);
			snapshot_invalidate();
			return NULL;
		}
	}

	pthread_mutex_lock(&lock);
	if (kind == LIST_FULL)
		for (i = 0; i < MAX_CACHE; i++)
			cache[i].seen = 0;
	for (i = 0; i < count; i++) {
		if (!live_call(&out[i]))
			continue;
		c = cache_get(out[i].cid, out[i].ifname, out[i].addresses, 1);
		c->seen = 1;
		c->ims |= ims;
		if (!empty(out[i].pcscf))
			continue;
		if (c->pcscf[0]) {
			(*strings)[i] = strdup(c->pcscf);
			if ((*strings)[i]) {
				out[i].pcscf = (*strings)[i];
				c->delivered = 1;
				changed = 1;
			}
		} else if (!c->queued && worker_running) {
			j = new_job(&out[i], c->ims);
			if (j) {
				c->queued = 1;
				j->next = *new_jobs;
				*new_jobs = j;
			}
		}
	}
	if (kind == LIST_FULL) {
		for (i = 0; i < MAX_CACHE; i++)
			if (cache[i].used && !cache[i].seen)
				cache[i].used = 0;
		old = snap;
		old_count = snap_count;
		snap = copy;
		snap_count = count;
		snap_valid = 1;
		copy = NULL;
	} else {
		snapshot_merge(copy, count);
	}
	pthread_mutex_unlock(&lock);

	free_calls(old, old_count);
	free_calls(copy, count);
	for (j = *new_jobs; j; j = j->next)
		LOGI("cid %d on %s: P-CSCF lookup queued", j->cid, j->ifname);
	if (!changed) {
		free(out);
		free(*strings);
		*strings = NULL;
		return NULL;
	}
	*out_len = count * sizeof(*out);
	return out;
}

static void free_fixed(RIL_Data_Call_Response_v11 *list, size_t len,
		       char **strings)
{
	size_t i;

	if (strings)
		for (i = 0; i < len / sizeof(*list); i++)
			free(strings[i]);
	free(strings);
	free(list);
}

/* ---- worker ------------------------------------------------------------- */

/*
 * Send rild the snapshot with the P-CSCFs filled in, if the call of the job
 * is still up and rild has not got its P-CSCF yet.
 */
static void deliver(const struct job *j)
{
	RIL_Data_Call_Response_v11 *copy = NULL;
	size_t count = 0, i;
	struct cache *c;
	int socket_id, ok = 0;

	pthread_mutex_lock(&deliver_lock);
	pthread_mutex_lock(&lock);
	c = cache_get(j->cid, j->ifname, j->addresses, 0);
	if (c && c->pcscf[0] && !c->delivered && snapshot_has(j)) {
		count = snap_count;
		copy = calloc(count, sizeof(*copy));
		ok = copy != NULL;
		for (i = 0; ok && i < count; i++)
			if (copy_call(&copy[i], &snap[i]))
				ok = 0;
		for (i = 0; ok && i < count; i++) {
			if (!live_call(&copy[i]) || !empty(copy[i].pcscf))
				continue;
			c = cache_get(copy[i].cid, copy[i].ifname,
				      copy[i].addresses, 0);
			if (!c || !c->pcscf[0])
				continue;
			free(copy[i].pcscf);
			copy[i].pcscf = strdup(c->pcscf);
			if (!copy[i].pcscf)
				ok = 0;
		}
		/* Only now that the list will go out. */
		for (i = 0; ok && i < count; i++) {
			if (!live_call(&copy[i]) || empty(copy[i].pcscf))
				continue;
			c = cache_get(copy[i].cid, copy[i].ifname,
				      copy[i].addresses, 0);
			if (c)
				c->delivered = 1;
		}
	}
	socket_id = last_socket;
	pthread_mutex_unlock(&lock);

	if (ok) {
		LOGI("cid %d on %s: data call list with the P-CSCF sent",
		     j->cid, j->ifname);
		((unsol_fn)rild_env->OnUnsolicitedResponse)(
			RIL_UNSOL_DATA_CALL_LIST_CHANGED, copy,
			count * sizeof(*copy), socket_id);
	}
	pthread_mutex_unlock(&deliver_lock);
	free_calls(copy, count);
}

enum { JOB_GONE, JOB_DONE, JOB_LOOKUP };

/* Called with lock held. */
static int job_state(const struct job *j, int *ims)
{
	struct cache *c;

	if (!snapshot_has(j))
		return JOB_GONE;
	c = cache_get(j->cid, j->ifname, j->addresses, 0);
	if (!c)
		return JOB_GONE;
	*ims = c->ims;
	return c->pcscf[0] ? JOB_DONE : JOB_LOOKUP;
}

/* One attempt. Returns 1 when the job must run again (at j->due). */
static int run_job(struct job *j)
{
	char pcscf[PCSCF_LEN];
	struct cache *c;
	int state, ims = 0, stored = 0;

	pthread_mutex_lock(&lock);
	state = job_state(j, &ims);
	pthread_mutex_unlock(&lock);
	if (state == JOB_GONE)
		LOGI("cid %d on %s: call gone, P-CSCF lookup stopped", j->cid,
		     j->ifname);
	if (state != JOB_LOOKUP)
		return 0;
	if (!enabled()) {
		/* Lookup switched off: a later list may queue it again. */
		pthread_mutex_lock(&lock);
		c = cache_get(j->cid, j->ifname, j->addresses, 0);
		if (c)
			c->queued = 0;
		pthread_mutex_unlock(&lock);
		return 0;
	}

	lookup(j, pcscf);
	j->attempt++;
	/* Look again: the call may be gone, or known as "ims" by now. */
	pthread_mutex_lock(&lock);
	state = job_state(j, &ims);
	if (pcscf[0] && state == JOB_LOOKUP) {
		c = cache_get(j->cid, j->ifname, j->addresses, 0);
		snprintf(c->pcscf, sizeof(c->pcscf), "%s", pcscf);
		stored = 1;
	}
	pthread_mutex_unlock(&lock);
	if (pcscf[0]) {
		LOGI("cid %d on %s: got P-CSCF from the modem: %s", j->cid,
		     j->ifname, pcscf);
		if (stored)
			deliver(j);
		return 0;
	}
	LOGI("cid %d on %s: no P-CSCF from the modem (try %u of %u)", j->cid,
	     j->ifname, j->attempt, (unsigned int)TRIES);
	/* First failure of an "ims" call: have the modem profile checked. */
	if (ims && !j->profile_asked) {
		j->profile_asked = 1;
		__system_property_set(PROP_PROFILE, "retry");
	}
	if (j->attempt >= TRIES)
		return 0;
	j->due = j->start;
	add_ms(&j->due, retry_ms[j->attempt]);
	return 1;
}

/* Takes the job that is due first, runs it with no lock held. */
static void *worker(void *arg)
{
	struct job **p, **first, *j;
	struct timespec t, due;
	int again;

	(void)arg;
	pthread_mutex_lock(&lock);
	for (;;) {
		first = NULL;
		for (p = &jobs; *p; p = &(*p)->next)
			if (!first || before(&(*p)->due, &(*first)->due))
				first = p;
		if (!first) {
			pthread_cond_wait(&jobs_cond, &lock);
			continue;
		}
		now(&t);
		if (before(&t, &(*first)->due)) {
			due = (*first)->due;
			pthread_cond_timedwait(&jobs_cond, &lock, &due);
			continue;
		}
		j = *first;
		*first = j->next;
		jobs_count--;
		pthread_mutex_unlock(&lock);

		again = run_job(j);

		pthread_mutex_lock(&lock);
		if (again) {
			j->next = jobs;
			jobs = j;
			jobs_count++;
		} else {
			free(j);
		}
	}
	return NULL;
}

static void worker_start(void)
{
	pthread_condattr_t cattr;
	pthread_attr_t attr;
	pthread_t thread;
	static int started;
	int ret;

	if (started)
		return;
	started = 1;
	pthread_condattr_init(&cattr);
	pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
	pthread_cond_init(&jobs_cond, &cattr);
	pthread_condattr_destroy(&cattr);

	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	ret = pthread_create(&thread, &attr, worker, NULL);
	pthread_attr_destroy(&attr);
	if (ret) {
		LOGW("cannot start the P-CSCF worker: error %d", ret);
		return;
	}
	pthread_setname_np(thread, "lumia-pcscf");
	pthread_mutex_lock(&lock);
	worker_running = 1;
	pthread_mutex_unlock(&lock);
}

/* ---- callbacks ---------------------------------------------------------- */

static void on_request(int request, void *data, size_t datalen, RIL_Token t,
		       int socket_id)
{
	if (request == RIL_REQUEST_SETUP_DATA_CALL ||
	    request == RIL_REQUEST_DATA_CALL_LIST ||
	    request == RIL_REQUEST_DEACTIVATE_DATA_CALL) {
		const char **args = data;
		struct pending *p;
		int ims, cid = -1;

		ims = request == RIL_REQUEST_SETUP_DATA_CALL && args &&
		      datalen >= 3 * sizeof(char *) && args[2] &&
		      !strcasecmp(args[2], "ims");
		if (request == RIL_REQUEST_DEACTIVATE_DATA_CALL && args &&
		    datalen >= sizeof(char *) && args[0])
			cid = atoi(args[0]);

		pthread_mutex_lock(&lock);
		p = &pending[pending_next++ % MAX_PENDING];
		p->token = t;
		p->request = request;
		p->ims = ims;
		p->cid = cid;
		pthread_mutex_unlock(&lock);
	}
	((request_fn)real_funcs->onRequest)(request, data, datalen, t,
					    socket_id);
}

static void on_request_complete(RIL_Token t, RIL_Errno e, void *response_data,
				size_t len)
{
	RIL_Data_Call_Response_v11 *fixed = NULL;
	int request = 0, ims = 0, cid = -1, i;
	size_t fixed_len = 0;
	char **strings = NULL;
	struct job *new_jobs = NULL;

	pthread_mutex_lock(&lock);
	for (i = 0; i < MAX_PENDING; i++) {
		if (pending[i].request && pending[i].token == t) {
			request = pending[i].request;
			ims = pending[i].ims;
			cid = pending[i].cid;
			pending[i].request = 0;
			pending[i].token = NULL;
			break;
		}
	}
	pthread_mutex_unlock(&lock);

	if (request == RIL_REQUEST_DEACTIVATE_DATA_CALL) {
		if (e == RIL_E_SUCCESS && cid >= 0)
			snapshot_remove(cid);
	} else if (request && e == RIL_E_SUCCESS) {
		fixed = process_list(response_data, len,
				     request == RIL_REQUEST_SETUP_DATA_CALL ?
				     LIST_SETUP : LIST_FULL,
				     ims, &fixed_len, &strings, &new_jobs);
	}
	if (fixed) {
		((complete_fn)rild_env->OnRequestComplete)(t, e, fixed,
							   fixed_len);
		free_fixed(fixed, fixed_len, strings);
	} else {
		((complete_fn)rild_env->OnRequestComplete)(t, e,
							   response_data, len);
	}
	queue_jobs(new_jobs);
}

/* Takes the socket id too: forwarded as is whatever the build of libril. */
static void on_unsolicited(int unsol, const void *data, size_t len,
			   int socket_id)
{
	RIL_Data_Call_Response_v11 *fixed = NULL;
	size_t fixed_len = 0;
	char **strings = NULL;
	struct job *new_jobs = NULL;

	if (unsol != RIL_UNSOL_DATA_CALL_LIST_CHANGED) {
		((unsol_fn)rild_env->OnUnsolicitedResponse)(unsol, data, len,
							    socket_id);
		return;
	}

	pthread_mutex_lock(&deliver_lock);
	pthread_mutex_lock(&lock);
	last_socket = socket_id;
	pthread_mutex_unlock(&lock);
	fixed = process_list(data, len, LIST_FULL, 0, &fixed_len, &strings,
			     &new_jobs);
	if (fixed)
		((unsol_fn)rild_env->OnUnsolicitedResponse)(unsol, fixed,
							    fixed_len,
							    socket_id);
	else
		((unsol_fn)rild_env->OnUnsolicitedResponse)(unsol, data, len,
							    socket_id);
	pthread_mutex_unlock(&deliver_lock);
	free_fixed(fixed, fixed_len, strings);
	queue_jobs(new_jobs);
}

static void *load_real(void)
{
	if (!real_handle) {
		real_handle = dlopen(REAL_RIL_PATH, RTLD_NOW);
		if (!real_handle)
			LOGW("cannot load %s: %s", REAL_RIL_PATH, dlerror());
	}
	return real_handle;
}

const RIL_RadioFunctions *RIL_Init(const struct RIL_Env *env, int argc,
				   char **argv)
{
	init_fn real_init;

	if (!load_real())
		return NULL;
	real_init = (init_fn)dlsym(real_handle, "RIL_Init");
	if (!real_init) {
		LOGW("RIL_Init missing in %s", REAL_RIL_PATH);
		return NULL;
	}
	rild_env = env;
	wrapped_env = *env;
	wrapped_env.OnRequestComplete = on_request_complete;
	wrapped_env.OnUnsolicitedResponse =
		(__typeof__(wrapped_env.OnUnsolicitedResponse))on_unsolicited;
	worker_start();

	real_funcs = real_init(&wrapped_env, argc, argv);
	if (!real_funcs)
		return NULL;
	wrapped_funcs = *real_funcs;
	wrapped_funcs.onRequest = (RIL_RequestFunc)on_request;
	LOGI("qcril wrapped (RIL version %d), P-CSCF lookup %s",
	     real_funcs->version, enabled() ? "on" : "off");
	return &wrapped_funcs;
}

/* SIM Access Profile: untouched, straight to qcril. */
const RIL_RadioFunctions *RIL_SAP_Init(const struct RIL_Env *env, int argc,
				       char **argv)
{
	init_fn real_sap;

	if (!load_real())
		return NULL;
	real_sap = (init_fn)dlsym(real_handle, "RIL_SAP_Init");
	return real_sap ? real_sap(env, argc, argv) : NULL;
}
