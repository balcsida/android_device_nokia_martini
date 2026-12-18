#
# Copyright (C) 2014 The CyanogenMod Project
# Copyright (C) 2026 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/nokia/martini

# Generic MSM8974 configuration files still come from the LineageOS msm8974
# common tree (OnePlus One / Find 7). Its msm8974.mk is no longer inherited:
# the list below is the generic part of it, without the Oppo pieces (NFC,
# touch gestures HAL, Oppo LED HAL and libinit, ConfigPanel, Oppo recovery
# updater and OTA TrustZone assertion) and with martini init scripts.
MSM8974_COMMON_PATH := device/oppo/msm8974-common

# Proprietary files first: files taken from the 930 (proprietary-local/)
# take precedence over the generic ones listed below.
$(call inherit-product, vendor/nokia/martini/martini-vendor.mk)

# Overlays (martini values first, they override the msm8974-common ones)
DEVICE_PACKAGE_OVERLAYS += \
    $(LOCAL_PATH)/overlay \
    $(MSM8974_COMMON_PATH)/overlay

# Screen (1080x1920, 5" AMOLED)
TARGET_SCREEN_HEIGHT := 1920
TARGET_SCREEN_WIDTH := 1080
PRODUCT_AAPT_CONFIG := normal
PRODUCT_AAPT_PREF_CONFIG := xxhdpi

# Android 16 on a phone that shipped with KitKat-era Android blobs
# (LineageOS 23.2 with the legacy patch sets of the LG F300 and Moto G ports):
#  - a compressed APEX is unpacked to /data and mounted with dm-verity, which
#    the 3.4 kernel cannot do for it;
#  - the recovery image is built, so that the OTA package gets its fstab.
PRODUCT_COMPRESSED_APEX := false
PRODUCT_BUILD_RECOVERY_IMAGE := true

# APEX
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/configs/ld.config.txt:$(TARGET_COPY_OUT_SYSTEM)/etc/swcodec/ld.config.txt

# Audio
# Policy and mixer paths: the msm8974 common tree leaves them to each device.
# mixer_paths.xml: the 1520 paths (OnePlus One base, same WCD9320 codec),
# which the stock 930 audio configuration matches; audio_platform_info.xml
# puts the loudspeaker on the secondary MI2S amplifier (TAS2552) with the
# stock ACDB IDs. Unverified on a 930 (DEVICE-MARTINI.md, "Audio").
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/audio_platform_info.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_platform_info.xml \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/mixer_paths.xml:$(TARGET_COPY_OUT_VENDOR)/etc/mixer_paths.xml \
    frameworks/av/services/audiopolicy/config/bluetooth_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml

# The MTP ACDB files are generic fallbacks: the 930's own calibration
# (vendor proprietary-local/, from its Windows firmware) wins when present.
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/audio/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Bluetooth_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Bluetooth_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_General_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_General_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Global_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Global_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Handset_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Handset_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Hdmi_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Hdmi_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Headset_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Headset_cal.acdb \
    $(MSM8974_COMMON_PATH)/audio/acdb/MTP_Speaker_cal.acdb:$(TARGET_COPY_OUT_SYSTEM)/etc/acdbdata/MTP/MTP_Speaker_cal.acdb

# Audio HAL 6.0 (the oldest that Android 16 builds). Bluetooth audio goes
# through the Bluetooth audio HAL (audio.bluetooth.default), which replaced
# audio.a2dp.default.
PRODUCT_PACKAGES += \
    android.hardware.audio.service \
    android.hardware.audio@6.0-impl:32 \
    android.hardware.audio.effect@6.0-impl:32 \
    android.hardware.bluetooth.audio-impl \
    audio.bluetooth.default \
    audio.primary.msm8974 \
    audio.r_submix.default \
    audio.usb.default \
    libqcompostprocbundle \
    libqcomvisualizer \
    libqcomvoiceprocessing

# The Bluetooth audio provider that the audio service loads registers with
# servicemanager, where the Bluetooth stack looks for it
PRODUCT_PROPERTY_OVERRIDES += \
    ro.vendor.audio.service.vndbinder=false

# The SoC has no A2DP offload
PRODUCT_SYSTEM_PROPERTIES += \
    persist.bluetooth.a2dp_offload.disabled=true \
    ro.bluetooth.a2dp_offload.supported=false

# Bluetooth
PRODUCT_PACKAGES += \
    android.hardware.bluetooth@1.0-impl \
    android.hardware.bluetooth@1.0-service \
    libbt-vendor

# libbt-vendor of the Qualcomm tree (hardware/broadcom/libbt has one too)
PRODUCT_SOONG_NAMESPACES += \
    hardware/qcom-caf/bt/libbt-vendor

# Boot animation
TARGET_BOOTANIMATION_HALF_RES := true

# Camera: QCamera2 HAL1 of msm8974-common (lumia-msm8974 fork, Lumia size
# tables) over the 2014 mm-camera2 daemon of the OnePlus One (vendor tree),
# with the Karma rear sensor and focus actuator plug-ins and the Skype_HD
# front sensor plug-in of camera-sensors/. The HAL turns the dual VFE on for
# the rear camera (4992-pixel mode) and off for the front one.
# The provider runs as a service of its own: the HAL is a vendor library and
# takes CameraParameters from libshim_camera_parameters (libshims/), since
# vendor code cannot load libcamera_client on Android 16.
PRODUCT_PACKAGES += \
    android.hardware.camera.provider@2.4-impl \
    android.hardware.camera.provider@2.4-service \
    camera.device@1.0-impl \
    camera.msm8974 \
    libshim_atomic \
    libshim_camera_parameters \
    libmmcamera_interface \
    libmmjpeg_interface \
    libqomx_core \
    libmmcamera_karma \
    libmmcamera_skyphd \
    libactuator_karma \
    libactuator_karma_camera \
    libactuator_karma_camcorder \
    libsensor1shim

# Arco camera app: the prebuilt release of msm8974-common (prebuilt/Arco),
# kept with its own signature so that newer releases install over it. This
# tree does not inherit msm8974.mk, where it is listed for the other devices.
PRODUCT_PACKAGES += \
    Arco

PRODUCT_PROPERTY_OVERRIDES += \
    persist.camera.isp.dualisp=1

# Charger: the charger mode of the health service, a vendor binary
PRODUCT_PACKAGES += \
    charger_res_images \
    charger_res_images_vendor
WITH_LINEAGE_CHARGER := false

# Data
PRODUCT_PACKAGES += \
    librmnetctl

# Device settings: LumiaParts (packages/apps/LumiaParts), shared with the
# 1520. Performance profile, double tap to wake, capacitive keys and their
# Quick Settings tiles, all through the LineageOS and AOSP settings (no sysfs
# access or SELinux rule of its own). Only when the app is checked out.
ifneq ($(wildcard packages/apps/LumiaParts/Android.bp),)
PRODUCT_PACKAGES += \
    LumiaKeyHandler \
    LumiaParts
endif

# DRM. libwvdrmengine.so links the protobuf library of the Android 10 VNDK.
PRODUCT_PACKAGES += \
    android.hardware.drm@1.0-impl \
    android.hardware.drm@1.0-service \
    android.hardware.drm-service.clearkey \
    libprotobuf-cpp-lite-v29

# FM radio. The 930 has it on Windows Phone: the FM function of the WCNSS
# (ACPI \_SB.RIVA.FMT0, QWCN\QCOM2150) with the Qualcomm FM transport
# driver on the APPS_FM SMD channel and the FM Radio app (registry
# FMRadio\OEM NotPresent = 0, RadioRegion 2: 87.5-108 MHz, 100 kHz steps).
# Here: the iris driver of the martini kernel (/dev/radio0), the LineageOS
# FMRadio app on the Qualcomm JNI (BOARD_HAVE_QCOM_FM), vendor.fm to open
# the SMD transport, and the INTERNAL_FM_TX routes of mixer_paths.xml. The
# headset cable is the antenna. Unverified on the phone.
PRODUCT_PACKAGES += \
    FMRadio \
    init.martini.fm.rc \
    init.martini.fm.sh

# Gatekeeper
PRODUCT_PACKAGES += \
    android.hardware.gatekeeper@1.0-service.software

# Graphics
#
# MDSS display HAL (gralloc.msm8974, hwcomposer.msm8974 through
# HWC2On1Adapter: layers composed by the MDP and streamed to the video mode
# AMOLED panel) and the Adreno 330 GPU blobs. Needs the kernel with MDSS
# continuous splash, the martini panel driver, OCMEM and KGSL: the default
# device tree msm8974-v2.2-martini. Brightness is the panel's DCS 0x51
# through lcd-backlight (0..255), screen off is FBIOBLANK (panel sleep in and
# reset); doze maps to full on and doze suspend to off (the MDSS driver has
# no low power state for video mode panels).
# The software and mdss modes of the 18.1 tree (TARGET_MARTINI_GRAPHICS) are
# gone: Android 16 has no SwiftShader OpenGL ES to draw with.
PRODUCT_PACKAGES += \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.composer@2.1-service \
    android.hardware.graphics.mapper@2.0-impl-2.1 \
    android.hardware.memtrack@1.0-impl \
    android.hardware.memtrack@1.0-service \
    android.hardware.renderscript@1.0-impl \
    disable_configstore \
    gralloc.msm8974 \
    hwcomposer.msm8974 \
    memtrack.msm8974 \
    liboverlay

# Adreno 330 blobs: libEGL_adreno / libGLESv*_adreno in vendor/lib/egl. The
# GPU has no Vulkan driver: the stub then reports an incompatible driver
# (frameworks/native patch), so apps that prefer Vulkan fall back to GLES.
PRODUCT_SYSTEM_PROPERTIES += \
    ro.hardware.egl=adreno \
    ro.vulkan.stub_incompatible_driver=true

# Bring-up builds (userdebug/eng). TODO: remove both for release builds.
#  - no RescueParty: a crash loop of a system app during bring-up must not
#    send the phone to the "factory reset?" recovery screen;
#  - the boot log on /data/vendor/bootlog (init.martini.bootlog.sh) is off:
#    the script never exits and costs CPU time and eMMC writes. Enable it
#    when needed with setprop persist.vendor.martini.bootlog 1.
ifneq ($(TARGET_BUILD_VARIANT),user)
PRODUCT_SYSTEM_PROPERTIES += \
    persist.sys.disable_rescue=true
endif

# GPS: the msm8974-common location HAL (gps.msm8974, built from source)
# behind the LineageOS legacy GNSS service. It talks QMI LOC to the modem
# through the libloc_api_v02 blob. See kit/gps/README.md.
# LineageOS dropped the legacy GNSS service after 18.1: it is built from
# gnss/ of this tree (the copy the LG F300 port of 23.2 keeps).
PRODUCT_PACKAGES += \
    android.hardware.gnss@1.0-impl.legacy \
    android.hardware.gnss@1.0-service.legacy \
    gps.msm8974

PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/gps/flp.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/flp.conf \
    $(LOCAL_PATH)/gps/gps.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/gps.conf \
    $(MSM8974_COMMON_PATH)/gps/izat.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/izat.conf \
    $(MSM8974_COMMON_PATH)/gps/sap.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/sap.conf

# Healthd. Battery BV-5QW, 2420 mAh (2500 mAh in some sources), Qi
# wireless charging through the PM8941 DC input. TODO: battery profile and
# charging limits are in the kernel (qpnp-bms/qpnp-charger), not here.
PRODUCT_PACKAGES += \
    android.hardware.health-service.qti \
    android.hardware.health-service.qti_recovery

# HIDL
PRODUCT_ENFORCE_VINTF_MANIFEST_OVERRIDE := true

# IPC router config
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/configs/sec_config:$(TARGET_COPY_OUT_VENDOR)/etc/sec_config

# Keymaster: no keystore.msm8974 module (it would need a QSEE app), so the
# 3.0 service runs its software implementation.
PRODUCT_PACKAGES += \
    android.hardware.keymaster@3.0-impl \
    android.hardware.keymaster@3.0-service

# Lights (display and key backlight, liblight/)
PRODUCT_PACKAGES += \
    android.hardware.light@2.0-impl \
    android.hardware.light@2.0-service \
    lights.msm8974

# LiveDisplay: colour calibration through the MDSS PCC (fb0/rgb, created by
# mdss_livedisplay).
PRODUCT_PACKAGES += \
    vendor.lineage.livedisplay-service.sysfs

$(call soong_config_set_bool,livedisplay_sysfs,enable_dcc,true)

# Media profile
PRODUCT_COPY_FILES += \
    frameworks/av/media/libstagefright/data/media_codecs_google_audio.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_telephony.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_telephony.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_video.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_video.xml \
    $(MSM8974_COMMON_PATH)/configs/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml \
    $(MSM8974_COMMON_PATH)/configs/media_codecs_performance.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_performance.xml \
    $(MSM8974_COMMON_PATH)/configs/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml

# Media
PRODUCT_PACKAGES += \
    libc2dcolorconvert \
    libOmxAacEnc \
    libOmxAmrEnc \
    libOmxCore \
    libOmxEvrcEnc \
    libOmxQcelp13Enc \
    libOmxVdec \
    libOmxVenc \
    libstagefrighthw

# Misc dependency packages
PRODUCT_PACKAGES += \
    libtinyxml \
    libxml2

# Android 16 always isolates vendor processes from the system libraries, so
# the blobs need vendor copies of the ones they link (list from readelf over
# the vendor trees): libbinder (netmgrd, qcril, libcneapiclient,
# libperipheral_client), libcrypto (libdrmdecrypt, liblbs_core,
# libmmqjpeg_codec), libhardware_legacy (qcril, libnetmgr), libnetutils
# (netmgrd, libcneapiclient), libpower (sensors.msm8974), libsqlite and
# libxml2 (qcril), libstagefright_foundation (libdrmdecrypt, libwvdrmengine),
# libui (eglsubAndroid, libCB), libz (libgsl). libstdc++.so is a link to
# libstdc++_vendor.so (Android.bp): the camera modules link it.
PRODUCT_PACKAGES += \
    libbinder.vendor \
    libcrypto.vendor \
    libhardware_legacy.vendor \
    libnetutils.vendor \
    libpower.vendor \
    libsqlite.vendor \
    libstagefright_foundation.vendor \
    libstdc++_vendor \
    libstdc++_vendor_link \
    libui.vendor \
    libxml2.vendor \
    libz.vendor

# qcril links AudioSystem of libmedia, which a vendor process cannot load:
# the vendor tree's copy of libril-qc-qmi-1.so links this stand-in instead
# (libshims/libshim_audiosystem.cpp).
PRODUCT_PACKAGES += \
    libshim_audiosystem

# Capacitive keys (Back, Start, Search: Synaptics F1A buttons, as on the
# 1520) and the key disabler used when the navigation bar is turned on
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/keylayout/gpio-keys.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/gpio-keys.kl \
    $(LOCAL_PATH)/keylayout/synaptics_rmi4_i2c.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/synaptics_rmi4_i2c.kl

PRODUCT_PACKAGES += \
    vendor.lineage.touch-service.martini

# Radio: Android 16 needs IRadio 1.4, the 2014 RIL speaks 1.1 at most. The
# wrapper in radio/ (from the Nexus 5 and LG F300 ports of 23.2) takes rild's
# service and publishes it as 1.4.
PRODUCT_PACKAGES += \
    android.hardware.radio@1.4-service.martini

# Radio: the Windows modem firmware leaves the USIM DETECTED until the host
# opens the provisioning session (ril/lumia-uim-bootstrap.c, shared with
# the Lumia 1520)
PRODUCT_PACKAGES += \
    lumia-uim-bootstrap

# VoLTE through phh's userspace IMS stack, built from packages/apps/PhhIms
# (the Android 16 source of the LG F300 port; ims/README.md describes the
# Android 11 build of the 18.1 tree). rild loads qcril through
# libril-lumia-pcscf, which adds the P-CSCF that qcril never reports;
# lumia-ims-profile makes the modem's "ims" profile usable (IPv4v6, P-CSCF in
# the PCO).
PRODUCT_PACKAGES += \
    PhhIms \
    libril-lumia-pcscf \
    lumia-ims-profile

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ims/privapp-permissions-me.phh.ims.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/privapp-permissions-me.phh.ims.xml

# NFC: the NXP PN544 of the 930 is a pre-NCI (HCI) chip, and the stack that
# drove it (the nxp variant of packages/apps/Nfc) ended with LineageOS 18.1.
# The HAL in nfc/ is an NCI controller in software on top of the old chip
# library (external/libnfc-nxp), so Android's own NFC stack reads tags with
# it. A reader only: no card emulation (no HCE feature), no secure element.
PRODUCT_PACKAGES += \
    android.hardware.nfc-service.martini \
    Tag

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.nfc.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.nfc.xml

# No ANT+ (the ANT HAL service is gone).

# Permissions
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/handheld_core_hardware.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/handheld_core_hardware.xml \
    frameworks/native/data/etc/android.hardware.audio.low_latency.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.audio.low_latency.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml \
    frameworks/native/data/etc/android.hardware.camera.flash-autofocus.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.flash-autofocus.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.front.xml \
    frameworks/native/data/etc/android.hardware.location.gps.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.location.gps.xml \
    frameworks/native/data/etc/android.hardware.sensor.light.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.light.xml \
    frameworks/native/data/etc/android.hardware.sensor.proximity.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.proximity.xml \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.gsm.xml \
    frameworks/native/data/etc/android.hardware.telephony.ims.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.ims.xml \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.jazzhand.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.jazzhand.xml \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.accessory.xml \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.direct.xml \
    frameworks/native/data/etc/android.software.midi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.midi.xml \
    frameworks/native/data/etc/android.software.sip.voip.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.sip.voip.xml

# Privapp Whitelist
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/configs/privapp-permissions-qti.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/privapp-permissions-qti.xml

# Power
# The power HAL takes its boosts from libmartini-perflock (perf/), named by
# ro.vendor.extension_library in system.prop: mpdecision, which serves them
# on the OnePlus One, cannot run without CPU hotplug.
PRODUCT_PACKAGES += \
    android.hardware.power-service-qti \
    libmartini-perflock

# Performance profiles (Lumia settings). LineageOS 23.2 has no
# PerformanceManager: the app stores the choice in
# persist.sys.lumia.perf_profile, libmartini-perflock waits on it and sets
# the CPU limits, and the power HAL passes Battery Saver to the library
# (perf/power-mode.cpp). This property tells the app that the build does so.
PRODUCT_SYSTEM_EXT_PROPERTIES += \
    ro.lumia.perf_profiles=true

# Key light that follows the display brightness (Lumia settings). The app
# stores the choice in persist.sys.lumia.buttons_follow_screen and the lights
# HAL (liblight) waits on it; this property tells the app that it does.
PRODUCT_SYSTEM_EXT_PROPERTIES += \
    ro.lumia.buttons_follow_screen=true

# CPU bandwidth (qcom,cpubw devfreq node): the device tree "cpufreq" governor
# stays, see init.martini.power.rc.

# Screen-off power without system suspend (lumia_screenoff kernel switches,
# init.martini.power.rc): handoff vote groups dropped while the screen is off.
# 0x29 = bus + Krait rails + MMSS (930: 235 -> 159 mA). 0x6a9 adds the XO
# voters (0x80), CE1 (0x200) and the GCC votes on the XO path (0x400), so the
# RPM can shut XO down. 0x6b9 adds the vdd_dig vote of the clock framework
# (0x10): held at the top corner it keeps the RPM out of vdd_min.
# Measured on the 930 overnight, cable out (0x6b9: Wi-Fi on, no SIM):
# 81.5 mA with 0x29, 61.7 mA with 0x6a9, 24.0 mA with 0x6b9. Airplane mode,
# 2.5 minute phases: about 30 mA with 0x6a9, 8-12 mA with 0x6b9.
# XO never shuts down with a USB cable in. Rollback: 0x6a9 or 0x29.
# 0x02 (QDSS) changes nothing: 0x6bb measured the same as 0x6b9.
# Never 0x04 (GPU/OCMEM): it hangs the ADSP. Never 0x40 with the XO groups: it
# also drops the OCMEM/ADSP config clocks and the ADSP stays awake.
PRODUCT_PROPERTY_OVERRIDES += \
    persist.vendor.martini.screenoff_groups=0x6b9 \
    persist.vendor.martini.tzpc=1 \
    persist.vendor.martini.screenoff_max_khz=0

# Screen on: persist.vendor.martini.screenon_groups is the mask of handoff
# vote groups that stay dropped while the screen is on (init.martini.power.rc,
# kernel lumia_screenoff.on_groups). Not set by default. It needs a kernel
# with on_groups; on one without it the write fails and nothing else happens.
# 0x31 = bus + vdd_dig + Krait rails. Measured on the 930, cable out, home
# screen, brightness 100, Wi-Fi on, no SIM: 277 mA with 0, 244 mA with 0x31,
# no display underruns. Only the idle home screen is tested, not video, games
# or the camera. Try it with: setprop persist.vendor.martini.screenon_groups 0x31

# Rootdir
PRODUCT_PACKAGES += \
    fstab.martini \
    init.martini.rc \
    init.martini.power.rc \
    init.martini.qcom.rc \
    init.martini.wifi.sh \
    init.martini.recovery.sh \
    init.qcom.bt.sh \
    init.martini.bootlog.sh \
    libbtqmishim \
    init.qcom.usb.rc \
    ueventd.martini.rc

# Seccomp
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/seccomp/mediacodec.policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/mediacodec.policy

# Sensors: sensors.martini on the kernel input drivers (sensors/), loaded by
# the 1.0 service (android.hardware.sensors@1.0-service;
# init.martini.sensors.rc adds the input group to it). It drives the
# APDS-9930 light/proximity sensor, on the application processor. On 18.1
# system_server loaded the HAL itself (passthrough), which the linker
# isolation of Android 16 rules out for the Qualcomm blobs behind it.
PRODUCT_PACKAGES += \
    android.hardware.sensors@1.0-impl \
    android.hardware.sensors@1.0-service \
    sensors.martini

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/sensors/init.martini.sensors.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.martini.sensors.rc

# Accelerometer, gyroscope and magnetometer sit behind the Qualcomm Sensor
# Core on the ADSP (ACPI \_SB.SEN1, QCOM2495), as on Windows Phone.
# MARTINI_SENSORS_SSC=true adds that stack (sensors/ssc/): the sensors
# registry of the 930 for sensors.qcom (sensor_def_qcomdev.conf), the daemon
# start, and the multihal config of the 1.0 impl (vendor/etc/sensors/
# hals.conf), which loads sensors.martini and sensors.martini_ssc side by
# side. sensors.martini_ssc (sensors/ssc/filter/) lists only the physical
# sensors of the Qualcomm sensors.msm8974 HAL and loads it once sensors.qcom
# serves its socket: opened earlier, that HAL lists no sensor and crashes
# system_server in poll(). sensors.qcom starts on "boot", after the ADSP is
# loaded at early-boot: started at zygote-start it made the ADSP fail to come
# out of reset (no audio, no sensors). Blobs: msm8974-common.
# Rollback without reflashing: setprop persist.vendor.martini.ssc 0, reboot.
# No step counter/detector: on Windows they are Nokia ADSP algorithms
# (SSC_NOKIA_*) that the Qualcomm HAL cannot reach.
MARTINI_SENSORS_SSC ?= true

ifeq ($(MARTINI_SENSORS_SSC),true)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/sensors/ssc/sensor_def_qcomdev.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/sensor_def_qcomdev.conf \
    $(LOCAL_PATH)/sensors/ssc/hals.conf:$(TARGET_COPY_OUT_VENDOR)/etc/sensors/hals.conf \
    $(LOCAL_PATH)/sensors/ssc/hals-martini.conf:$(TARGET_COPY_OUT_VENDOR)/etc/sensors/hals-martini.conf \
    $(LOCAL_PATH)/sensors/ssc/init.martini.ssc.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.martini.ssc.rc \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.sensor.compass.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.compass.xml \
    frameworks/native/data/etc/android.hardware.sensor.gyroscope.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.gyroscope.xml

PRODUCT_PACKAGES += \
    sensors.martini_ssc

# Only the physical sensors from sensors.msm8974: its SAM algorithm
# sensors need ADSP services that the Windows image does not publish (the
# framework builds rotation vector, game and geomagnetic rotation vector
# from the physical ones). The wake-up copies are left out as well.
PRODUCT_PROPERTY_OVERRIDES += \
    persist.vendor.martini.ssc=1 \
    ro.qti.sdk.sensors.gestures=false \
    ro.qti.sensors.amd=false \
    ro.qti.sensors.cmc=false \
    ro.qti.sensors.facing=false \
    ro.qti.sensors.game_rv=false \
    ro.qti.sensors.georv=false \
    ro.qti.sensors.gtap=false \
    ro.qti.sensors.ir_proximity=false \
    ro.qti.sensors.pam=false \
    ro.qti.sensors.pedometer=false \
    ro.qti.sensors.pick_up=false \
    ro.qti.sensors.rmd=false \
    ro.qti.sensors.scrn_ortn=false \
    ro.qti.sensors.smd=false \
    ro.qti.sensors.step_counter=false \
    ro.qti.sensors.step_detector=false \
    ro.qti.sensors.tap=false \
    ro.qti.sensors.tilt=false \
    ro.qti.sensors.tilt_detector=false \
    ro.qti.sensors.vmd=false \
    ro.qti.sensors.wu=false
endif

# Thermal config: the 930's own thresholds (Windows DSDT thermal zones) for
# the msm8974-common thermal-engine blob, without hotplug actions.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/thermal-engine-8974.conf:$(TARGET_COPY_OUT_VENDOR)/etc/thermal-engine-8974.conf

# TimeKeep
PRODUCT_PACKAGES += \
    timekeep \
    TimeKeep

# USB
PRODUCT_PACKAGES += \
    android.hardware.usb@1.3-service.basic

# Vibrator: the motor driver takes its input from LINEOUT2/LINEOUT4 of the
# codec and is enabled by PM8941 GPIO 8, raised through the timed_output
# vibrator of the kernel (qcom,vibrator@c000). The HAL in vibrator/ plays the
# drive waveform on MultiMedia9 for the length of each vibration.
# The HAL must only be declared while timed_output/vibrator exists: a failing
# vibrator HAL blocks system_server in VibratorService.vibratorInit.
PRODUCT_PACKAGES += \
    android.hardware.vibrator-service.martini

# WiFi
# WCNSS_cfg.dat is a generic fallback: the 930's own qcwlan8974cfg.dat
# (vendor proprietary-local/) wins when present. The NV file is generic.
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/wifi/WCNSS_cfg.dat:$(TARGET_COPY_OUT_VENDOR)/firmware/wlan/prima/WCNSS_cfg.dat \
    $(MSM8974_COMMON_PATH)/wifi/WCNSS_qcom_cfg.ini:$(TARGET_COPY_OUT_VENDOR)/firmware/wlan/prima/WCNSS_qcom_cfg.ini \
    $(MSM8974_COMMON_PATH)/wifi/WCNSS_qcom_wlan_nv.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/wlan/prima/WCNSS_qcom_wlan_nv.bin

PRODUCT_PACKAGES += \
    android.hardware.wifi-service \
    hostapd \
    libwpa_client \
    wcnss_service \
    wpa_supplicant

PRODUCT_PACKAGES += \
    wpa_supplicant.conf

# The msm8974-common modules for these are only defined for bacon/find7/n3
PRODUCT_COPY_FILES += \
    $(MSM8974_COMMON_PATH)/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf \
    $(MSM8974_COMMON_PATH)/wifi/p2p_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/p2p_supplicant_overlay.conf

# Audio bring-up tools (userdebug/eng)
PRODUCT_PACKAGES_DEBUG += \
    tinycap \
    tinymix \
    tinyplay

# Bring-up debugging: adbd runs as root from the first boot (userdebug,
# ro.debuggable=1); adb is enabled by default on debuggable builds and
# SELinux is permissive from the kernel command line.
PRODUCT_SYSTEM_DEFAULT_PROPERTIES += \
    service.adb.root=1

# ART garbage collector: the 3.4 kernel has no userfaultfd, so the runtime
# uses the concurrent copying collector. With the default the build tries to
# read the kernel version, gets "<unknown-kernel>" for this kernel and
# compiles the boot image and every app for the userfaultfd collector. The
# phone then refuses all of it (odrefresh: "Userfaultfd GC check failed"),
# compiles the boot image and system_server again on /data at the first boot
# and runs the system apps from their vdex until the background job gets to
# them.
PRODUCT_ENABLE_UFFD_GC := false

# ART reads the whole odex and vdex of an app into the page cache when the
# app starts in the foreground (100 MB each by default, runtime_libart.mk).
# On 1.8 GB that throws the code of every other app out: SystemUI.odex alone
# is 60 MB, Settings.odex 48 MB. Leave it to page faults. The system
# partition's own values cannot be changed here (duplicate property), the
# product ones are read later and win.
PRODUCT_PRODUCT_PROPERTIES += \
    dalvik.vm.madvise.odexfile.size=0 \
    dalvik.vm.madvise.vdexfile.size=0

# Dexpreopt: system apps opened often, compiled in full (on top of the
# defaults, SystemUI and the launcher). Without a profile at build time these
# apps otherwise run interpreted until the background dexopt has seen them
# used. Measured on the Lumia 930 against speed-profile with a real profile
# (cold start): Calculator 384 -> 299 ms, Clock 641 -> 540, Contacts 465 ->
# 408, Messaging 422 -> 380, Calendar 476 -> 443, Jelly 769 -> 723, Recorder
# 290 -> 269. Not the large ones: Files and Music start faster with their
# profile. The list is here because this product does not inherit msm8974.mk
# of the common tree. The launcher is in it since 23.2: it is no default
# there and came out of the build as "verify", which is interpreted code.
PRODUCT_DEXPREOPT_SPEED_APPS += \
    Launcher3QuickStep \
    Settings \
    Dialer \
    TeleService \
    Contacts \
    DeskClock \
    Etar \
    ExactCalculator \
    Jelly \
    messaging \
    Recorder

$(call inherit-product, $(SRC_TARGET_DIR)/product/product_launched_with_k.mk)

# Recovery: blocking FunctionFS for adbd (kernel 3.4)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/init.recovery.martini.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.martini.rc

# OTA updates in Settings > System > Updater. The Updater reads "ota", a
# JSON asset of the latest GitHub release of this repository (written with
# tools/updater-json.py of msm8974-common when the release is made; GitHub
# never serves "latest" from a pre-release), downloads the zip to /data and
# reboots into the recovery, which installs it from the block map
# uncrypt leaves in /cache (lk1st boots the recovery partition on the
# "recovery" reboot reason). The installer never writes the recovery
# partition, since TWRP only runs from the PC: when it holds no boot image,
# init.martini.recovery.sh writes the recovery of the build there after boot.
# A TWRP the user installed stays, it installs Updater packages as well.
# "Update recovery" in the Updater (persist.vendor.recovery_update, off as in
# LineageOS) refreshes the LineageOS recovery with every build.
# The URI goes to /product/build.prop: Android 11 has no
# PRODUCT_SYSTEM_PROPERTIES and drops it without a warning. A writable
# property holds at most 91 bytes, hence the short asset name.
PRODUCT_PRODUCT_PROPERTIES += \
    lineage.updater.uri=https://github.com/lumia-msm8974/android_device_nokia_martini/releases/latest/download/ota
