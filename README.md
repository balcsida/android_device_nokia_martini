# Device tree for the Nokia Lumia 930 (martini) — LineageOS 18.1

**Status (2026-12-04): released builds run on a real Lumia 930 (RM-1045).** Latest build, install guide and
the full list of what works: [giannoccarol.github.io/roms/lumia-930](https://giannoccarol.github.io/roms/lumia-930/).

| Works on the phone | Not yet |
|---|---|
| Display, touch, double tap to wake; Wi-Fi, Bluetooth, NFC | VoLTE: only with a P-CSCF given by hand. On Yettel HU outgoing calls and SMS then run over IMS, incoming calls still arrive through 2G (15/12); on Iliad calls fall back to 3G (`503 BEARER_RELEASED`); see `ims/README.md` |
| SIM, LTE data, SMS, **calls with earpiece and microphone** | No system suspend on this firmware (blocked on purpose): about 24 mA with the screen off (Wi-Fi on, no SIM, 14/12) |
| **GPS with a satellite fix** (14 satellites, 6 m, 15/11) | A SIM inserted with the phone on is only read after a restart (the modem has no hot swap) |
| Both cameras, flash and torch, hardware video | A flash capture with the lens covered keeps the LED on |
| Speaker, vibration, accelerometer, gyroscope, magnetometer, light and proximity sensor, charging (also Qi wireless) | |

| | |
|---|---|
| SoC | Qualcomm MSM8974 (Snapdragon 800), 4x Krait 400, ARMv7 |
| GPU | Adreno 330 |
| RAM / storage | 2 GB / 32 GB eMMC, no microSD |
| PMIC / codec | PM8941 + PM8841 / WCD9320, TAS2552 speaker amplifier |
| Wi-Fi / BT | WCNSS Pronto (WCN3680) |
| Display | 5" 1080x1920 AMOLED, DSI video mode, ~441 ppi (density 480) |
| Touch | Synaptics RMI4, BLSP1 I2C2 0x4b, IRQ GPIO61 |
| Sensors | APDS-9930 light/proximity (BLSP1 I2C3 0x39, application processor); accelerometer (0x1e), magnetometer (0x0f) and gyroscope (0x68) on BLSP2 QUP6 behind the ADSP Sensor Core |
| Battery | BV-5QW, 2420 mAh (2500 mAh in some sources), Qi wireless charging |
| Cameras | 20 MP PureView rear (Karma module, OIS, focus, LED flash), 1.2 MP front: both work with the msm8974-common QCamera2 HAL and the plug-ins in `camera-sensors/` (camera control interface at 400 kHz) |
| Vibrator | motor driver fed from LINEOUT2/LINEOUT4 of the codec, enabled by PM8941 GPIO 8: driven by the HAL in `vibrator/` |
| Keys | volume up (PM8941 GPIO5), volume down (RESIN), camera focus/shutter (PM8941 GPIO4/3), power; on-screen navigation |
| Variants | RM-1045 (RM-1087 reported, unverified) |

The Lumia Icon / 929 (RM-927, "vanquish") ships a different Windows
firmware set and is not a target of this tree.

## Origin: the Lumia 1520 (bandit) tree

This tree is a copy of
[android_device_nokia_bandit](https://github.com/lumia-msm8974/android_device_nokia_bandit)
(branch `lineage-18.1`, commit `7262727`), the LineageOS 18.1 port of the
Lumia 1520, which has the same SoC and the same Windows Phone firmware
family and boots. The first commit is that tree with every name changed from
bandit to martini; each later commit is one adaptation, so
`git log -p` shows the whole difference from the 1520.

Inherited unchanged in principle (same SoC/firmware, still to be verified on
the 930):

- boot chain: Nokia UEFI → bootmgr → BootShim → lk1st (`lk2nd`, branch
  `martini`) → `boot.img` (zImage + appended DTB `msm8974-v2.2-martini`,
  base `0x10000000`). The ELF loaded by BootShim must have its entry point
  at `0x7cc00000` on the 930 (`0x0ff00000` on the 1520);
- restricted Windows Phone TrustZone (`msm_tz_restricted=1`): no SCM CPU
  bring-up (cores 1-3 through the UEFI parking mailboxes), no system
  suspend, no hotplug, no QSEE (software keymaster, gatekeeper, FDE);
- idle power collapse (experimental, since v17): the cores
  collapse through the same TrustZone call Windows uses and resume through
  the UEFI parking mailbox; with all four down the L2 goes off and the RPM
  gets the sleep set (kernel `lumia_tzpc`, `lumia_tzpc.l2=4` on the command
  line). Always-on display 307 -> 255 mA.
  `setprop persist.vendor.martini.tzpc 0` turns it off. With the screen off
  the RPM shuts XO down and reaches vdd_min (handoff groups in
  `persist.vendor.martini.screenoff_groups`, see `device.mk`).
  `persist.vendor.martini.screenon_groups` keeps groups dropped with the
  screen on too (not set by default, needs `on_groups` in the kernel:
  277 -> 244 mA on the idle home screen with `0x31`);
- helpers: `libmartini-perflock` (power HAL boosts without
  mpdecision; it also holds the Adreno at 389 MHz or faster during touch,
  fling and launch boosts, `persist.vendor.perflock.gpu_floor_mhz`, 0 =
  off, and keeps the CPU boost through continuous scrolling),
  `libbtqmishim`, `libaudioclient_shim`;
- modem: PIL with SSD decryption in the kernel, `lumia-uim-bootstrap`
  (opens the USIM provisioning session the Windows MPSS leaves DETECTED; it
  accepts `ro.boot.hardware` bandit and martini), QMI RIL from the generic
  MSM8974 blobs, `rmt_storage` on the copied EFS partitions;
- VoLTE through phh IMS ported to Android 11 (`ims/README.md`): the
  generic qcril is loaded by `libril-lumia-pcscf`, which adds the P-CSCF
  that qcril never reports, and `lumia-ims-profile` makes the modem's `ims`
  profile usable (IPv4v6, P-CSCF in the PCO) or creates one when the modem
  has none. On a 930 with Yettel HU outgoing calls and SMS work with the
  P-CSCF set by hand; the wrapper has not run on a phone since its rewrite;
- Wi-Fi/Bluetooth: Pronto with the phone's own NV, MAC and BD address
  provisioned into `/persist` from the Windows DPP partition
  (`init.martini.wifi.sh`, `init.qcom.bt.sh`);
- audio: WCD9320 mixer paths with the loudspeaker on the TAS2552 amplifier
  on the secondary MI2S (BLSP1 QUP5 0x40, enable PM8941 GPIO20). The stock
  930 audio configuration (ACPI tables, codec driver, ACDB device to codec
  path map) is the 1520 one, so the 1520 routes and measured mic inputs
  apply: earpiece EAR, headset HPH + ADC2, main mic DMIC3, speakerphone mic
  DMIC4; speaker on ACDB device 70 as on Windows;
- GPS through the msm8974-common location HAL and QMI LOC;
- partition layout created inside the Windows Data space by the installer.

Adapted for the 930:

- product `lineage_martini`, model "Lumia 930", OTA assert `martini,RM-1045`;
- density 480 (5" 1080p), AMOLED video mode panel; always-on display (off
  by default) uses the display DOZE state, where the kernel keeps the MDP
  streaming, puts the panel in DCS idle mode (Windows Glance sequence) and
  holds a wakeup source (`doze_display_state_supported`, no doze suspend);
- lights HAL (`liblight`): the `lcd-backlight` device of the MDSS panel
  driver (the AMOLED brightness is a DCS command, no WLED fallback) and the
  key backlight (PM8941 KPDBL rows), which can follow the display level;
- on-screen navigation bar (`config_showNavigationBar`,
  `qemu.hw.mainkeys=0`), no key disabler; hardware keys declared: camera
  and volume;
- no microSD (fstab, TWRP);
- sensors HAL: APDS-9930 light/proximity, also accepting the input names of
  the 1520 driver (`bandit-light`, `bandit-prox`). The 3-axis sensors are
  driven by the Qualcomm Sensor Core on the ADSP, as on Windows: the
  experimental stack in `sensors/ssc/` (registry of the 930 from its Windows
  qcSensors settings, `sensors.qcom`, `sensors.msm8974` next to
  `sensors.martini` through the 1.0 multihal) is built by default
  (`MARTINI_SENSORS_SSC=false` leaves it out) and has never run on a 930;
  rollback on the phone: `setprop persist.vendor.martini.ssc 0`, reboot;
  `sensors/ssc/check-sensor-def.py` checks the registry against the Windows
  values;
- NFC (this branch, LineageOS 23.2): the PN544 speaks HCI, the protocol
  from before NCI, and Android's NFC stack only speaks NCI now (the NXP
  variant of the NFC app ended with 18.1). The service in `nfc/`
  (`android.hardware.nfc-service.martini`) is an NCI controller in
  software on top of the old chip library (`external/libnfc-nxp`, see
  Building). The 22 EEPROM settings of the stock 930 driver are in
  `nfc/pn544_board.c`; the chip of the test phone already held all of
  them. It reads and writes tags: no card emulation (so no payments), no
  peer-to-peer, no secure element. A MIFARE Classic card shows up as a
  plain NfcA tag, and one exchange with an ISO-DEP card may take 1.2 s at
  most. Read on a phone so far: an ISO-DEP type A card (17/12/2026); tags
  with NDEF content, writes and the types B, F and V are untried.
  `pn544_test` (built on request, not installed) tests the chip and the
  controller without Android's stack;
- thermal: `configs/thermal-engine-8974.src.conf` for the msm8974 blob,
  shipped as `configs/thermal-engine-8974.conf` without comments
  (`configs/gen-thermal-conf.sh`): the blob reads only the first 5120
  bytes of the file, and the documented one lost every rule after the
  first nine until ROM 20261123. It has the passive/critical temperatures
  of the stock DSDT thermal zones where they use a sensor the blob reads
  (TSENS, PM8941 die, PA_THERM): GPU step-wise at 85 C, shutdown at 105 C
  (90 C on tsens 2, 85 C on PA_THERM). Skin limits from the 14 Windows
  zones on SYS_THERM2 (46-54 C: CPU, GPU, charging current, display,
  camera), read as `pa_therm1`, with a shutdown at 65 C (Windows has it
  at 56 C; no Android phone of this SoC generation shuts down on a skin
  sensor that low, and most not at all): this needs the kernel
  that renames the ADC_TM zones (`martini-thermal-adc`). The CPU limits
  are monitors with fixed steps: cores from 85 C (as on the LG G2/G3; 75 C
  on the OnePlus One, 90 C by default), PoP memory from 80 C, down to a
  floor of 1190 MHz. The step-wise rules of the blob have no lower bound
  and fell to 300 MHz with the camera on, where the whole SoC heats, not
  the CPU; below 960 MHz the camera exposure swings between bright and
  dark; no hotplug actions;
- CPU bandwidth (DDR bus vote): the device tree `cpufreq` governor, which
  follows the CPU frequency. `cpubw_hwmon`, used on the OnePlus One, does
  not work on the Lumias (its interrupt never fires): it kept the bus at
  100 MHz and doubled app start times until the 21/11/2026 fix;
- power profile: BV-5QW 2420 mAh, cpufreq steps of a speed bin 2 MSM8974
  v2 (2150400 kHz top) with the Nexus 5 currents; unmeasured.

Layout: `BoardConfig.mk`, `device.mk`, `lineage_martini.mk`; `init/`
(`libinit_martini`), `liblight/`, `sensors/` (`sensors.martini`), `nfc/`
(`android.hardware.nfc-service.martini`), `ril/`, `perf/`, `libshims/`,
`rootdir/`
(`fstab.martini`, `init.martini.*`, `ueventd.martini.rc`), `audio/`,
`overlay/`, `sepolicy/`, `twrp/`; `sensors/ssc/` (Sensor Core, optional);
`tools/bench/` (scripts that measure how the phone runs, not built).

## Building

With the local manifest of
[martini-manifests](https://github.com/lumia-msm8974/martini-manifests) in
a LineageOS 18.1 checkout:

```
source build/envsetup.sh
lunch lineage_martini-userdebug
m bacon
```

On LineageOS 23.2 the NFC service also needs `external/libnfc-nxp`, which
LineageOS dropped after 18.1: its `lineage-18.1` branch with an
`Android.bp` in place of the `Android.mk`, branch `lineage-23.2` of
[android_external_libnfc-nxp](https://github.com/balcsida/android_external_libnfc-nxp).

`TARGET_MARTINI_GRAPHICS=software` builds the fallback display stack on the
UEFI framebuffer (see `device.mk`) if the MDSS panel driver does not work.

The phone's own firmware and calibration are taken from its Windows
firmware by `vendor/nokia/martini/extract-local.sh` and never committed.

## Device settings

[LumiaParts](https://github.com/lumia-msm8974/android_packages_apps_LumiaParts)
(`packages/apps/LumiaParts`, branch `lineage-18.1`, shared with the 1520)
adds *Settings > System > Lumia settings*, a launcher icon and two Quick
Settings tiles for what this tree provides:

- performance profiles: the five LineageOS profiles of
  `android.hardware.power-service-qti` (`TARGET_USES_INTERACTION_BOOST`),
  applied by `libmartini-perflock`;
- double tap to wake (`TARGET_TAP_TO_WAKE_NODE`, `config_supportDoubleTapWake`);
- capacitive keys: on-screen navigation bar through the key disabler
  (`vendor.lineage.touch@1.0-service.martini`) and the key backlight
  (PM8941 KPDBL, `config_deviceSupportsButtonBrightnessControl`), which can
  follow the screen brightness: `persist.sys.lumia.buttons_follow_screen`,
  read by `liblight` (`ro.lumia.buttons_follow_screen` shows the switch).

Besides the LineageOS and AOSP settings that LineageParts also uses, it
sets two properties of its own, the performance profile and the key light
that follows the screen; their SELinux types are in `sepolicy/system_ext`. `device.mk`
adds it when the app is checked out.

## OTA updates

The LineageOS Updater (*Settings > System > Updater*) reads
`https://github.com/lumia-msm8974/android_device_nokia_martini/releases/latest/download/ota`
(`lineage.updater.uri` in `device.mk`; a writable property holds at most 91
bytes, hence the short name). Every release needs that JSON file next to
its zip:

```
device/oppo/msm8974-common/tools/updater-json.py <zip> --repo lumia-msm8974/android_device_nokia_martini --tag <tag>
gh release upload <tag> ota -R lumia-msm8974/android_device_nokia_martini
```

GitHub serves `latest` only from the release marked Latest, so a
pre-release is never offered.

The Updater downloads the zip to `/data`, uncrypt writes the block map to
`/cache` and the phone reboots with the `recovery` reason, which lk1st turns
into a boot of the recovery partition. The installer leaves that partition
empty (TWRP only runs from the PC): when it holds no boot image,
`init.martini.recovery.sh` writes the LineageOS recovery of the build there
after boot. A TWRP the user installed there is left alone, since TWRP also
installs from the block map. *Update recovery* in the Updater menu
(`persist.vendor.recovery_update`, off by default as in LineageOS) refreshes
the LineageOS recovery with every build and would replace TWRP. GApps and
Magisk stay through `addon.d`, as with a sideload. lk1st ignores the recovery command in `misc`: if an update is cut
off, choose *Recovery* in the lk1st menu to run it again.

Builds made before this setting never look for updates, so the first build
with it has to be installed by hand. Not tested on a phone yet.

## FM radio (unverified on a 930)

The 930 has FM radio on Windows Phone, through the FM core of the WCN3680:
the stock image enumerates it as a function of the WCNSS (ACPI
`\_SB.RIVA.FMT0`, `QWCN\QCOM2150`), its Qualcomm transport driver talks
to the Pronto firmware over the `APPS_FM` SMD channel, and the FM Radio
app is not hidden (`FMRadio\OEM\NotPresent` 0, region 2: 87.5-108 MHz,
100 kHz). Android uses the same channel:

- kernel: `radio-iris` and `radio-iris-transport` (`/dev/radio0`, kernel
  branch `martini-fm`); the `qcom,iris-fm` node of `msm8974.dtsi` is
  already on;
- `FMRadio` (packages/apps/FMRadio) on the Qualcomm JNI
  (vendor/qcom/opensource/libfmjni, `BOARD_HAVE_QCOM_FM`), which starts
  `vendor.fm` (`init.martini.fm.rc`, `init.martini.fm.sh`) to open the SMD
  transport;
- audio: the FM core feeds the LPASS internal FM port (`INT_FM_TX`).
  FMRadio records it (`fm-virtual-record capture-fm`, MultiMedia2) and
  plays it on the normal outputs, speaker included; the hostless `play-fm`
  path of the audio HAL (`AUDIO_FEATURE_ENABLED_FM_POWER_OPT`) only reaches
  the headphones;
- the headset cable is the antenna: nothing selects another one (libfmjni
  asks for the internal antenna only with
  `vendor.hw.fm.internal_antenna=true`; no internal FM antenna is known on
  the 930).

Not done: the calibration that Windows runs (`fm_qsoc_patches` is not in
the tree), and the search thresholds of the Windows registry
(`Tuner\Audio\FmRadio`: SINR 3, SINR samples 10, interference 109/115,
RMSSI first stage -112, CF0 15000), since libfmjni reads the values of
`fm_srch_af_th.conf` from the wrong group.


The kernel starts the modem as on the 1520: MSA self-auth, MBA at
0x0d100000 and modem at 0x08000000 (their ELF addresses, inside the stock
UEFI "Subsystem Reserved 0" region), both SSD-encrypted with the 930's own
key and decrypted by the TrustZone while PIL loads them. The radio stack is
the 1520 one: `rmt_storage` on the EFS copies, `qmuxd`, `netmgrd`, the QMI
RIL blob, `lumia-uim-bootstrap` once `qmuxd` runs. No explicit ordering is
needed: the first QMI/SMD client blocks in the kernel until the modem is
up. GPS needs the modem (QMI LOC).

The kernel gate (`/sys/module/pil_q6v5_mss/parameters/`):

- at most `max_attempts` (3) starts per boot, restarts after a crash
  included; none at all after the PBL, the MBA or the TrustZone rejected an
  image; `attempts` shows how many were made;
- a modem that crashes when no start is left is shut down and stays off
  until the next boot (no subsystem restart, so no kernel panic loop).

Kill switch, from the lightest to the strongest:

- in Android: `setprop persist.vendor.martini.modem 0` (as root), reboot.
  `init.martini.qcom.rc` writes `boot_enabled=0` at early-boot, before
  `rmt_storage` and `qmuxd`; back on with
  `setprop persist.vendor.martini.modem 1` and a reboot;
- at run time, for the current boot only:
  `echo 0 > /sys/module/pil_q6v5_mss/parameters/boot_enabled`;
- if Android does not get that far: boot (do not flash) the same boot.img
  with `pil_q6v5_mss.boot_enabled=0` added to its command line
  (`fastboot boot`), then set the property from that boot.

The gate parameters carry their own label (`sysfs_pil_mss`) for
`vendor_init`, which runs the `write` commands of `/vendor/etc/init`.

## Bring-up settings (turn off for releases)

On non-user builds `device.mk` sets:

- `persist.sys.disable_rescue=true`: no RescueParty factory reset prompt
  after a crash loop;
- `persist.vendor.martini.bootlog=1`: `init.martini.bootlog.sh` copies
  `dmesg`, `ps -A`, `getprop` and the recent logcat to
  `/data/vendor/bootlog/` every 5 s for 30 minutes of each boot (previous
  boot in `*.prev.txt`), since the phone has no pstore or last_kmsg. The
  periodic `sync` costs eMMC writes: it must be off in release builds.

## SELinux

Builds are permissive from the kernel command line
(`androidboot.selinux=permissive`, `BoardConfig.mk`) until the policy has
been checked on a 930. `MARTINI_SELINUX_ENFORCING=true m bacon` builds the
same tree without it, so the phone starts enforcing; only the boot image
changes.

`sepolicy/` holds what the martini pieces need on top of
`device/qcom/sepolicy-legacy` and `device/oppo/msm8974-common/sepolicy`,
written from a review of the init scripts and services and from the
denials of the permissive 1520 boots (same stack):

- `lumia-uim-bootstrap` gets its own domain: without one init would not
  start it in enforcing mode (on the 1520 it ran as `init`);
- `vendor_init`: `/dev/wcnss_wlan` (Pronto firmware load), swappiness
  (`proc_swappiness`), the modem gate; the `persistent` (FRP) node moved
  to `ueventd.martini.rc`, as `chown` in an init script only changes the
  by-name link;
- `init.martini.wifi.sh` (`qti_init_shell`): the cfg file in
  `/data/vendor/wifi` and the bind mounts over `/vendor/firmware`;
- gralloc on `/dev/graphics/fb0`; `hci_qcomm_init` on the WCNSS
  `smd_channel_ready` node;
- `file_contexts` regexes for sysfs nodes whose path holds a device or bus
  number known only on the phone (battery and charger supplies, RTC, light
  sensor, touch attributes) and for the MDSS `lcd-backlight` LED, which
  would otherwise be plain `sysfs` and not writable by the light HAL;
- `sepolicy-swiftshader/` and `PRODUCT_REQUIRES_INSECURE_EXECMEM_FOR_SWIFTSHADER`
  only in the `software` and `mdss` graphics modes (shader JIT).

Checked offline: the vendor policy and the full policy compile with the
SDK 30 tools of the build (`checkpolicy`, `secilc`), with no neverallow
failure beyond those the userdebug tree already has, and `checkfc` accepts
`file_contexts`. Never booted: collect `dmesg` and `logcat | grep avc`
from a permissive boot before trying `fastboot boot` with an enforcing
boot image. `init.martini.bootlog.sh` stays permissive on userdebug builds.

## TODO

Read from the stock ACPI tables and registry of the RM-1045 FFU (done):
capacitive keys (Back, Start, Search on F1A, as on the 1520) and their
KPDBL backlight, NFC (NXP PN544 on I2C6 0x2b, EEPROM settings), touch and
double tap timing, auto brightness curve, I2C bus numbers (touch i2c-2,
light sensor i2c-4, NFC i2c-3).

Still open:

- [x] accelerometer, gyroscope, magnetometer on the Sensor Core (DSDT
      `\_SB.SEN1`, QCOM2495, as on the Nexus 5): does the Windows ADSP image
      take the registry of `sensors.qcom`, and are the axes right
      (`sensors/ssc/`, on by default, `persist.vendor.martini.ssc 0` to turn it off)?
- [ ] product code(s) of the phone (RM-1045, RM-1087) for the OTA assert;
- [x] audio: which DMIC is which on the 930 (DMIC2 main, DMIC1 second; DMIC3/4 silent);
- [ ] vibrator: a vibration during a call also reaches the earpiece path
      (MultiMedia9 shares SLIMBUS_0_RX); a separate back end needs a kernel
      change;
- [ ] camera: a flash capture with the lens covered never leaves the
      preflash estimation and keeps the LED on until the daemon restarts;
- [ ] VoLTE (`ims/README.md`): incoming calls over IMS (Yettel HU tells the
      930 that IMS voice is not supported and pages it for a CS call), the
      P-CSCF without the property (`libril-lumia-pcscf`, not run on a phone
      since its rewrite), and the modem crash at the start that follows an
      `adb reboot` while the phone is registered;
- [ ] SIM hot swap: the modem reports no hot swap support for the slot
      (QMI UIM card status). A QMI UIM power down and power up of the slot
      brought the card back once, after it had been pulled and put back
      with the phone running. It does not help a phone that was started
      without a SIM (the power up fails at once), and a power up with the
      slot empty leaves the slot dead until a restart, so nothing does it
      automatically.

To extract from the 930 Windows firmware (FFU or the phone's MainOS):

- [ ] ADSP, modem + MBA, WCNSS, Venus images and `qcwlan8974cfg.dat`;
- [x] ACDB audio calibration files (vendor, from DEVICE.SOC_QC8974.MARTINI);
- [ ] DPP provisioning (Wi-Fi NV/MAC, Bluetooth address) through the
      installer.

To test on the phone:

- [ ] lk1st load addresses and boot of `boot.img`; SMP through the parking
      mailboxes; cpufreq range and speed bin (top step 1958400, 2150400 or
      2265600 kHz, `power_profile.xml`);
- [ ] thermal-engine: sections loaded (the log lists them at start: count
      them against the file), GPU device found, temperatures under load at
      the real thresholds; `pa_therm1` (skin) against the
      temperature of the back cover before trusting the skin rules;
- [ ] GPU floor: `min_pwrlevel` at 1 while scrolling, back to 3 after;
- [ ] MDSS panel and `lcd-backlight` range; always-on display: idle mode
      entry/exit, double tap from it, current draw against a normal screen
      on (`/sys/module/mdss_fb/parameters/video_doze` 1/0);
- [x] touch, double tap to wake; [ ] keys and key backlight (which KPDBL row);
- [x] NFC chip (PN544 with the 930 EEPROM settings) and a card read on
      23.2; [ ] tags with NDEF content, writing; [ ] SIM card emulation;
- [x] Wi-Fi, Bluetooth, modem (UIM bootstrap, SIM, data, SMS, calls), GPS fix;
- [x] audio routes: speaker, earpiece, microphones (also in calls); [ ] headset;
- [ ] battery and Qi charging (power supply sysfs paths);
- [ ] installer partition layout against the 930 GPT (unique names: no
      second `userdata`).

## Credits

- [LineageOS](https://github.com/LineageOS): `android_device_oppo_msm8974-common`,
  `android_device_oneplus_bacon`, `android_device_oppo_common` and the
  msm8974 kernel tree (OnePlus One / Find 7), the base of the bandit and
  martini trees.
- [TheMuppets](https://github.com/TheMuppets): `proprietary_vendor_oppo`
  (generic MSM8974 blobs).
- LineageOS and the Code Aurora Forum: `packages/apps/FMRadio`,
  `vendor/qcom/opensource/libfmjni` and `fm-commonsys`, whose FM start
  sequence (`vendor.fm`, `vendor.hw.fm.*`, the CAF `init.qcom.fm.sh`)
  `init.martini.fm.sh` follows; the radio-iris drivers of the kernel.
- The Android Open Source Project: the Nexus 5 (hammerhead) power profile,
  the source of the CPU currents and placeholder values in
  `power_profile.xml`.
- Markynose (Mark Buchok), lumia930-linux (the repository is no longer online):
  the 930 hardware map from its DSDT/SSDT (touch, light/proximity sensor,
  keys, battery), boot chain and SMP through the UEFI parking mailboxes,
  which the idle power collapse also uses to resume.
- 2314372037 ("zh"), [android_device_nokia_martini](https://github.com/2314372037/android_device_nokia_martini)
  (LineageOS 17.1, branch `lineage-17.1`, `da9e108`): the first Android port
  that boots on the 930; used for comparison (TAS2552 speaker route,
  partition layout, key mappings) and for the codec route of the vibra
  motor driver ("N2183", LINEOUT2/LINEOUT4, `0426fcb`).
- KorelisLabs, [lumia-1520-mainline](https://github.com/KorelisLabs/lumia-1520-mainline):
  boot chain, hardware map and TrustZone findings for the 1520 (also the
  addresses of its BLSP2 QUP6 sensors, which the shared Sensor Core
  configuration of the 930 points to).
- sonic011gamer, [Lumia-Drivers](https://github.com/sonic011gamer/Lumia-Drivers)
  (`c57daab`): the Windows driver packages of the 930; the Sensor Core
  registry in `sensors/ssc/` is decoded from the qcSensors settings of the
  `OEM.SOC_QC8974.NMO` package (and of the official FFU).
- Android4Lumia950 (djokcho, EpicLPer, j0sh1x, sonic011gamer and the
  community): the Lumia 950/950 XL Android port this project follows.
- msm8916-mainline, [lk2nd](https://github.com/msm8916-mainline/lk2nd), and
  Mainline4Lumia, [lk2nd](https://github.com/Mainline4Lumia/lk2nd) branch
  `martini-support`: base of lk1st.
- imbushuo, [boot-shim](https://github.com/imbushuo/boot-shim).
- René Lergner (HeathCliff), [WPinternals](https://github.com/ReneLergner/WPinternals).
- [TeamWin](https://github.com/TeamWin): TWRP.
- Pierre-Hugues Husson (phhusson), [phhusson/ims](https://github.com/phhusson/ims),
  and krazey, [krazey/ims](https://github.com/krazey/ims) (`a3fec01`): the
  userspace IMS stack of `ims/`, with amikhasenko, ewan-xu (AEC3),
  Langsdorff (clangsdorff) and TrebleDroid; details in `ims/README.md`.
- [libqmi](https://gitlab.freedesktop.org/mobile-broadband/libqmi): QMI WDS
  definitions used to check the raw requests of `ril/lumia-ril-pcscf.c` and
  `ril/lumia-ims-profile.c`.
