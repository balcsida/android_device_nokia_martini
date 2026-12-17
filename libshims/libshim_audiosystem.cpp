/*
 * Copyright (C) 2020 The LineageOS Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// The Qualcomm RIL (libril-qc-qmi-1.so) links AudioSystem of libmedia, which
// the vendor linker namespace cannot load. It uses it to tell the audio HAL
// the voice session and call state ("vsid", "call_state"); nothing is
// forwarded here, so the audio HAL is built without multi voice sessions and
// starts the voice call itself (BoardConfig.mk). From the LG F300 port of
// LineageOS 23.2.

#define LOG_TAG "libshim_audiosystem"

#include <log/log.h>
#include <utils/Errors.h>
#include <utils/String8.h>

namespace android {

class AudioSystem {
  public:
    static String8 getParameters(int ioHandle, const String8& keys);
    static status_t setParameters(int ioHandle, const String8& keyValuePairs);
    static void setErrorCallback(void (*cb)(int));
};

String8 AudioSystem::getParameters(int ioHandle, const String8& keys) {
    ALOGD("getParameters(%d, \"%s\") is not forwarded", ioHandle, keys.c_str());
    return String8();
}

status_t AudioSystem::setParameters(int ioHandle, const String8& keyValuePairs) {
    ALOGD("setParameters(%d, \"%s\") is not forwarded", ioHandle, keyValuePairs.c_str());
    return NO_ERROR;
}

void AudioSystem::setErrorCallback(void (*)(int)) {}

}  // namespace android
