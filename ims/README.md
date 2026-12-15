# VoLTE on the Lumia 930: phh IMS for Android 11

Voice over LTE without the Qualcomm IMS stack. The modem only carries the
IMS PDN (APN `ims`); registration, IPsec and calls are done on the
application processor by phh IMS, a userspace SIP/IMS stack that acts as the
device MmTel `ImsService`. The voice is an AP VoIP stream
(`config_use_voip_mode_for_ims`), not a modem voice session.

Status on a 930 (15/11/2026, Iliad): the framework binds phh, the IMS PDN
comes up on `rmnet1` and phh registers (USIM AKA, IPsec, `REGISTER 200 OK`)
**only with a P-CSCF given by hand** (`persist.ims.pcscf_fallback`): the
wrapper cannot read it, because qmuxd offers QMI on one connection only
(instance 0x80, `rmnet0`). Calls do not work yet: Iliad ends the INVITE
with `503 PO: ASR: BEARER_RELEASED` (the dedicated voice bearer is
released) and phh falls back to a CS call. Without the property phh does
not register, so calls stay on CS.

Status on a 930 (14-15/12/2026, Yettel Hungary), with the P-CSCF given by
hand and the wrapper's lookup off (`persist.vendor.lumia.ril_pcscf=0`):

- this modem has no `ims` profile of its own, so `lumia-ims-profile`
  created one (run by hand as root for the test). The IMS PDN on `rmnet1`
  then gets four P-CSCF addresses in the PCO;
- phh registers about 50 s after the kernel starts, also after a restart;
- outgoing calls work (62 s, AMR-WB, RTP both ways, clean hang-up) and SMS
  goes over IMS in both directions;
- incoming calls do not come over IMS: the phone is paged for a CS call,
  drops to 2G, and is back on LTE and registered again about 11 s after
  the call ends. The network reports "IMS voice not supported" to this
  phone (QMI NAS system info). Setting the modem's voice domain preference
  to "IMS preferred" and attaching again did not change that, and the same
  SIM gets VoLTE in an iPhone. Not found out: whether it is what the modem
  advertises about itself or a device list on the operator's side;
- `adb reboot` while the phone is registered makes the modem crash at the
  next start, 14 s after it comes out of reset (3 of 3). The kernel then
  restarts the modem, the phone freezes and resets, and the second start
  is fine. It did not happen after a restart from the power menu (1 of 1)
  or with the IMS PDN up but phh not registered (1 of 1). A hard reset
  while registered is not tested.

With the lookup on, the wrapper as it was before its rewrite hung rild on
this phone when the `ims` call came up (see below).

## Pieces

| Piece | Where | What it does |
|---|---|---|
| `PhhIms` | `ims/Android.bp`, `prebuilt/PhhIms.apk` | phh IMS (krazey fork) with the patches of `patches/`, re-signed with the platform key, in `priv-app` |
| `libril-lumia-pcscf` | `ril/lumia-ril-pcscf.c` | rild loads it instead of qcril (`vendor.rild.libpath`); it fills the P-CSCF of the data calls, which the MSM8974 qcril never reports |
| `lumia-ims-profile` | `ril/lumia-ims-profile.c` | sets the modem's `ims` 3GPP profiles to IPv4v6 with the P-CSCF asked in the PCO, and creates such a profile when the modem has none |
| overlays | `overlay/` | VoLTE available, no VT/WFC, VoIP audio mode for IMS calls, `config_ims_mmtel_package` = `me.phh.ims`, CarrierConfig for Iliad (222-50) and Yettel Hungary (216-01) |
| permissions | `ims/privapp-permissions-me.phh.ims.xml` | privileged permissions of the app |

### Why the RIL wrapper

Android 11 takes the P-CSCF only from the data call response. The qcril blob
has no P-CSCF code at all (it never calls `dsi_iface_ioctl()`), and on Iliad
the IMS PDN has no DNS server, so the 3GPP DNS fallback of phh cannot work
either. For every active call with an empty P-CSCF field the wrapper opens a
QMI WDS client on the same rmnet port, with the IP family of the call, and
reads the runtime settings (`GET_RUNTIME_SETTINGS`: P-CSCF IPv4 list `0x23`,
IPv6 list `0x2e`, plus the IP address, which must match the call). Results
are cached per call. `persist.vendor.lumia.ril_pcscf=0` makes it a pure
pass-through; setting `rild.libpath`/`vendor.rild.libpath` back to
`/system/vendor/lib/libril-qc-qmi-1.so` removes it.

The first version did the lookup on the thread that delivered the data
call, with its lock held. On a 930 with Yettel that hung rild as soon as
the `ims` call came up: the QMI client library calls back into qcril with
its own locks held, and those threads then waited for the wrapper. It also
used the rmnet index as the QMI instance, and asked only for IPv4 on an
`IPV4V6` call. qmuxd does offer QMI on the other ports: the instance is
0x80 + the rmnet index, and ports other than `rmnet0` have to be
registered first (`qmi_cci_qmux_xport_register()`). A test tool read the
four P-CSCF addresses of the `ims` call on `rmnet1` that way.

The wrapper now never asks the modem from the threads that call it. They
only fill in what is already cached and queue a job. One worker thread does
the QMI work: it asks when the call is seen and again 1, 3 and 6 s later.
When it learns a P-CSCF it sends rild a `RIL_UNSOL_DATA_CALL_LIST_CHANGED`
of its own, a copy of the last list with the address filled in, which
Android 11 should turn into a link properties update (`DcController`). phh
waits for that update when it has no P-CSCF.
**This version has not run on a phone yet.** It builds, and a test on the PC
with a stand-in qcril and stand-in QMI passes under the address and thread
sanitizers.

When an `ims` call comes up without a P-CSCF the wrapper sets
`vendor.radio.lumia_ims_profile=retry`, which runs `lumia-ims-profile` again.

### The modem profile

The vendor lookup inside rild (QDP) reuses the modem profile whose APN
matches. When the modem has no persistent `ims` profile (the 930 with a
Yettel SIM), QDP creates a temporary one named `qdp_profile` for every IMS
call, without the PCO flag, and deletes it afterwards, so the network never
sends the P-CSCF and there is nothing to fix. `lumia-ims-profile` then
creates a persistent 3GPP profile named `lumia-ims` (APN `ims`, IPv4v6,
P-CSCF in the PCO, IM CN signalling flag), which QDP reuses. It is written
to the modem's storage once and survives restarts. The calls were tested
with the IM CN flag set; registration also worked with a profile without it.
`/vendor/bin/lumia-ims-profile --delete` removes it,
`persist.vendor.lumia.ims_profile_create=0` turns the creation off. The
modem saves a profile change about 90 s later, so a restart right after one
loses it.

## Building the APK

phh IMS needs Kotlin 1.9 and the LineageOS 18.1 tree has 1.3.61, so the APK
is built in the LineageOS 23.2 tree of the 950 XL port, with
`min_sdk_version: "30"` and 32-bit JNI libraries linked against the NDK:

1. sources: [krazey/ims](https://github.com/krazey/ims) at `a3fec01`
   (submodules `app/jni/rnnoise` `f94e734`, `app/jni/webrtc-aec3`
   `6b11f0f` with its own `base/abseil` `852fc61`), then
   `git am patches/*.patch`:
   - `0001`: one 20 ms frame per input buffer of the AMR encoder (crash of
     the software encoder on the first microphone read, found on the 950 XL);
   - `0002`: Android 11 (API 30): per-slot `ImsService` entry points,
     subscription changes followed by the service, `PhoneStateListener`,
     registered PLMN from the operator numeric, Android 11 equivalents of
     the Android 12-13 calls, build flags;
   - `0003`: no override of `ImsFeature.initialize()`, which is final on
     Android 11 (the class failed to load with a `LinkageError` as soon as
     the framework bound the service); the feature starts from
     `onFeatureReady()` or the first subscription update instead.
   - `0004`: PhhImsService starts the feature right after
     `createMmTelFeature()`, once `initialize()` has set the context: on
     Android 11 the framework calls `onFeatureReady()` only after the
     feature reports READY, so waiting for it never started the feature.
2. build `PhhIms` in a LineageOS 21+ tree. The project builds it in the
   tree of the 950 XL port, next to that port's own PhhIms, so the modules
   get other names there (`build-env/build-phhims-a11.sh`, not part of this
   repository): the JNI libraries of `prebuilt/PhhIms.apk` are
   `librnnoise_jni_martini.so` and `libwebrtc_aec_jni_martini.so`, with
   `System.loadLibrary()` changed to match; nothing else differs.

`prebuilt/PhhIms.apk`: krazey `a3fec01` + `patches/` (phh branch
`martini-a11` @ `9d0aa8b`), sha256 `5ebbb0cf…`, `minSdkVersion` 30,
armeabi-v7a only.

## Trying it

After installing a build with these changes (no wipe needed):

```sh
adb shell getprop vendor.radio.lumia_ims_profile      # done
adb logcat -b main -s LumiaIMS LumiaRIL                # profile and P-CSCF
adb shell cmd phone ims get-ims-service -d -s 0 -f 1   # me.phh.ims
adb logcat | grep -E 'PHH|SipHandler|ImsResolver|IpSec'
adb shell dumpsys telephony_ims | grep -i registr
```

Settings → Network → SIM → 4G calling must be on. Rollback without a new
build: `adb shell setprop persist.vendor.lumia.ril_pcscf 0` and
`adb shell pm disable me.phh.ims`, then reboot.

If qcril stops answering data requests after a crash of the IMS stack:
`setprop ctl.restart netmgrd`, then `setprop ctl.restart ril-daemon`.

The setup that was tested on Yettel keeps the wrapper's lookup off and
gives phh the P-CSCF in a property (as root):

```sh
adb shell setprop persist.vendor.lumia.ril_pcscf 0
adb shell setprop persist.ims.pcscf_fallback <P-CSCF address>
```

The address is one of those the network sends in the PCO of the `ims`
call. The tests read them with a QMI test tool that is not in this tree;
the rewritten wrapper logs them (`LumiaRIL`) when its lookup is on.
Restart from the power menu afterwards, not with `adb reboot` (see the
modem crash in the status above).

## Limits

Voice only, on LTE: no SRVCC (the call drops when LTE is lost), no video
calls, no Wi-Fi calling (IWLAN needs IPsec tunnel interfaces that the 3.4
kernel lacks), emergency calls on CS. SMS stays on CS on Iliad (carrier
configuration) and went over IMS on Yettel. Incoming calls arrive on CS on
Yettel.

## Credits

- Pierre-Hugues Husson (phhusson), [phhusson/ims](https://github.com/phhusson/ims):
  the userspace IMS stack (GPL-2.0).
- krazey, [krazey/ims](https://github.com/krazey/ims): the LineageOS fork
  used as the base (`a3fec01`).
- amikhasenko, [amikhasenko/ims](https://github.com/amikhasenko/ims) and
  [rnnoise](https://github.com/amikhasenko/rnnoise): in-tree `Android.bp`,
  P-CSCF DNS fallback, noise suppression submodule.
- ewan-xu, [AEC3](https://github.com/ewan-xu/AEC3): echo cancellation
  submodule.
- Langsdorff (clangsdorff), [clangsdorff/ims](https://github.com/clangsdorff/ims):
  the `config_use_voip_mode_for_ims` idea.
- TrebleDroid, [vendor_hardware_overlay](https://github.com/TrebleDroid/vendor_hardware_overlay):
  FLOSS-IMS overlay.
- Carrier data: [vorot93/pixel-carriersettings](https://github.com/vorot93/pixel-carriersettings)
  (`iliad_it`), [open-carrier-data](https://github.com/open-carrier-data/open-carrier-data),
  LineageOS `vendor/apn`.
- [libqmi](https://gitlab.freedesktop.org/mobile-broadband/libqmi): QMI WDS
  message and TLV definitions used to check the raw requests.
- The Lumia 950 XL port of this project (`cityman-ims-profile`, the
  `cityman` phh patches): the design this one follows.
