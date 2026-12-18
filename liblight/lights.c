/*
 * Copyright (C) 2008 The Android Open Source Project
 * Copyright (C) 2014 The Linux Foundation. All rights reserved.
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Lights HAL for the Nokia Lumia 930: display and key backlight. The AMOLED
 * panel has no WLED: its brightness is a DCS command (0x51) sent by the
 * MDSS panel driver (bl_ctrl_dcs), which exposes it as the lcd-backlight
 * LED class device: max_brightness 255, scaled by mdss_fb to the panel
 * range 1..255 of the device tree (0 stays 0), so the value written here
 * is the DCS level. With the simple-framebuffer fallback kernel there is
 * no lcd-backlight and the writes fail (logged once).
 * The three capacitive keys have backlight LEDs (Windows touch settings:
 * LedCount 3), lit on the 1520 by
 * the PM8941 KPDBL rows (kpdbl-pwm-1..4), driven together; the stock ACPI
 * tables of the 930 give its key light the same PMIC block. The buttons
 * light is only offered when those LED class devices exist. No
 * notification LED.
 * The key light can follow the display: when the Lumia settings set
 * persist.sys.lumia.buttons_follow_screen, a lit key light takes the level
 * of the display instead of its own (BUTTON_BRIGHTNESS), and changes with
 * it. The framework still decides when the keys are lit (timeout, only when
 * touched). A thread waits on the property, so a change applies at once.
 * TODO: check on the phone the brightness levels against the panel
 * luminance, and which KPDBL row is wired.
 * Derived from the CAF/LineageOS msm8974 liblight.
 */

#define LOG_TAG "lights.martini"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <hardware/hardware.h>
#include <hardware/lights.h>
#include <log/log.h>
#include <sys/system_properties.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char LCD_FILE[] = "/sys/class/leds/lcd-backlight/brightness";
static const char LCD_MAX_FILE[] = "/sys/class/leds/lcd-backlight/max_brightness";

/* Capacitive key backlight: the four PM8941 KPDBL rows, driven together */
static const char *const BUTTON_FILES[] = {
    "/sys/class/leds/kpdbl-pwm-1/brightness",
    "/sys/class/leds/kpdbl-pwm-2/brightness",
    "/sys/class/leds/kpdbl-pwm-3/brightness",
    "/sys/class/leds/kpdbl-pwm-4/brightness",
};

#define NUM_BUTTON_FILES (sizeof(BUTTON_FILES) / sizeof(BUTTON_FILES[0]))

/* Set by the Lumia settings (LumiaParts) */
static const char FOLLOW_PROP[] = "persist.sys.lumia.buttons_follow_screen";

/* Under g_lock */
static int g_lcd = -1;         /* display level from the framework, 0..255; -1: none yet */
static int g_buttons;          /* key light level from the framework, 0..255 */
static int g_buttons_out = -1; /* level last written to the KPDBL rows */
static int g_follow;           /* the key light follows the display */
static int g_follow_thread;

static int read_int(const char *path, int def)
{
    char buffer[16];
    int fd, n;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return def;
    n = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    if (n <= 0)
        return def;
    buffer[n] = '\0';
    return atoi(buffer);
}

static int write_int(const char *path, int value)
{
    static int already_warned;
    char buffer[20];
    int fd, bytes, written;

    fd = open(path, O_WRONLY);
    if (fd < 0) {
        if (!already_warned) {
            ALOGE("write_int failed to open %s (%s)", path, strerror(errno));
            already_warned = 1;
        }
        return -errno;
    }

    bytes = snprintf(buffer, sizeof(buffer), "%d\n", value);
    written = write(fd, buffer, bytes);
    close(fd);
    return written == bytes ? 0 : -errno;
}

static int rgb_to_brightness(const struct light_state_t *state)
{
    int color = state->color & 0x00ffffff;

    return ((77 * ((color >> 16) & 0xff)) + (150 * ((color >> 8) & 0xff)) +
            (29 * (color & 0xff))) >> 8;
}

/* The display level on the framework's scale, also before its first write */
static int lcd_level_locked(void)
{
    int max, cur;

    if (g_lcd >= 0)
        return g_lcd;
    max = read_int(LCD_MAX_FILE, 255);
    cur = read_int(LCD_FILE, 255);
    if (max <= 0)
        max = 255;
    return cur * 255 / max;
}

static int update_buttons_locked(void)
{
    unsigned int i;
    int err = 0, level = g_buttons;

    if (level && g_follow)
        level = lcd_level_locked();
    if (level == g_buttons_out)
        return 0;
    for (i = 0; i < NUM_BUTTON_FILES; i++) {
        int ret;

        if (access(BUTTON_FILES[i], F_OK))
            continue;
        ret = write_int(BUTTON_FILES[i], level);
        if (ret)
            err = ret;
    }
    g_buttons_out = err ? -1 : level;
    return err;
}

static int set_light_backlight(struct light_device_t *dev,
                               const struct light_state_t *state)
{
    int err;

    if (!dev)
        return -1;

    int brightness = rgb_to_brightness(state);

    pthread_mutex_lock(&g_lock);
    /* Scale 0..255 to the range of the panel driver */
    int max = read_int(LCD_MAX_FILE, 255);
    if (max <= 0)
        max = 255;
    err = write_int(LCD_FILE, brightness * max / 255);
    g_lcd = brightness;
    if (g_buttons && g_follow)
        update_buttons_locked();
    pthread_mutex_unlock(&g_lock);
    return err;
}

static int set_light_buttons(struct light_device_t *dev,
                             const struct light_state_t *state)
{
    int err;

    if (!dev)
        return -1;

    int brightness = rgb_to_brightness(state);

    pthread_mutex_lock(&g_lock);
    g_buttons = brightness;
    err = update_buttons_locked();
    pthread_mutex_unlock(&g_lock);
    return err;
}

/* Reads the property at start and whenever it changes (as libmartini-perflock) */
static void *follow_thread(void *arg)
{
    const prop_info *pi = NULL;
    uint32_t serial = 0;     /* of the property, once it exists */
    uint32_t any_serial = 0; /* of all properties, until then */

    (void)arg;
    for (;;) {
        int follow = property_get_bool(FOLLOW_PROP, 0);

        pthread_mutex_lock(&g_lock);
        if (follow != g_follow) {
            g_follow = follow;
            update_buttons_locked();
        }
        pthread_mutex_unlock(&g_lock);

        /*
         * The property does not exist before the first choice: wait for any
         * property then. A serial of 0 never matches, so the first wait
         * returns at once and no change is missed.
         */
        if (!pi)
            pi = __system_property_find(FOLLOW_PROP);
        if (pi) {
            __system_property_wait(pi, serial, &serial, NULL);
        } else {
            uint32_t before = any_serial;

            __system_property_wait(NULL, any_serial, &any_serial, NULL);
            if (any_serial == before)
                sleep(5);
        }
    }
    return NULL;
}

static void start_follow_thread(void)
{
    pthread_t thread;

    pthread_mutex_lock(&g_lock);
    g_follow = property_get_bool(FOLLOW_PROP, 0);
    if (!g_follow_thread) {
        if (pthread_create(&thread, NULL, follow_thread, NULL)) {
            ALOGE("cannot start the key light thread");
        } else {
            pthread_detach(thread);
            g_follow_thread = 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

/* The buttons light exists only when the kernel registers a KPDBL row */
static int have_buttons(void)
{
    unsigned int i;

    for (i = 0; i < NUM_BUTTON_FILES; i++)
        if (!access(BUTTON_FILES[i], F_OK))
            return 1;
    return 0;
}

static int close_lights(struct light_device_t *dev)
{
    free(dev);
    return 0;
}

static int open_lights(const struct hw_module_t *module, const char *name,
                       struct hw_device_t **device)
{
    struct light_device_t *dev;

    int (*set_light)(struct light_device_t *dev,
                     const struct light_state_t *state);

    if (!strcmp(LIGHT_ID_BACKLIGHT, name))
        set_light = set_light_backlight;
    else if (!strcmp(LIGHT_ID_BUTTONS, name) && have_buttons()) {
        set_light = set_light_buttons;
        start_follow_thread();
    } else
        return -EINVAL;

    dev = calloc(1, sizeof(*dev));
    if (!dev)
        return -ENOMEM;

    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.version = 0;
    dev->common.module = (struct hw_module_t *) module;
    dev->common.close = (int (*)(struct hw_device_t *)) close_lights;
    dev->set_light = set_light;

    *device = (struct hw_device_t *) dev;
    return 0;
}

static struct hw_module_methods_t lights_module_methods = {
    .open = open_lights,
};

struct hw_module_t HAL_MODULE_INFO_SYM = {
    .tag = HARDWARE_MODULE_TAG,
    .version_major = 1,
    .version_minor = 0,
    .id = LIGHTS_HARDWARE_MODULE_ID,
    .name = "Lumia 930 lights module",
    .author = "The LineageOS Project",
    .methods = &lights_module_methods,
};
