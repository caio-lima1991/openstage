# SPDX-License-Identifier: GPL-3.0-or-later

# JNI entry points are resolved by the JVM from the exact Java_<package>_<class>_<method>
# symbol name. R8 must not rename, merge, or remove NativeStage or its native methods.
-keep class audio.openstage.android.nativebridge.NativeStage { *; }

# Preserve every native method declared on any class so JNI lookup never breaks.
-keepclasseswithmembernames class * {
    native <methods>;
}
