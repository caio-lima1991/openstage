// SPDX-License-Identifier: GPL-3.0-or-later

import java.util.Properties
import org.jetbrains.kotlin.gradle.dsl.JvmTarget
import org.jetbrains.kotlin.gradle.tasks.CInteropProcess

plugins {
    kotlin("multiplatform")
    kotlin("plugin.serialization")
    id("com.android.library") apply false
}

// Android is configured when an SDK is actually available.  Linux builds and
// tests must work on machines that only have the Kotlin/Native toolchain, so
// the Android target is opt-in via ANDROID_HOME, ANDROID_SDK_ROOT, a
// local.properties sdk.dir entry, or -Popenstage.enableAndroid=true.
val localPropertiesFile = rootProject.file("local.properties")
val localProperties = Properties().apply {
    if (localPropertiesFile.isFile) {
        localPropertiesFile.inputStream().use { load(it) }
    }
}
val androidSdkAvailable: Boolean =
    providers.gradleProperty("openstage.enableAndroid").orNull == "true" ||
        providers.environmentVariable("ANDROID_HOME").orNull?.isNotBlank() == true ||
        providers.environmentVariable("ANDROID_SDK_ROOT").orNull?.isNotBlank() == true ||
        localProperties.getProperty("sdk.dir")?.isNotBlank() == true

if (androidSdkAvailable) {
    apply(plugin = "com.android.library")
} else {
    logger.lifecycle(
        "openstage: Android SDK not found; configuring the linuxX64 target only " +
            "(set ANDROID_HOME or pass -Popenstage.enableAndroid=true to enable Android)",
    )
}

val nativeCoreBuildDir = rootProject.layout.buildDirectory.dir("native-core")
val nativeCoreLibDir = nativeCoreBuildDir.get().asFile.resolve("core")

val nativeCompilerOverride: String? =
    providers.gradleProperty("openstage.nativeCompiler").orNull
        ?: if (providers.environmentVariable("CI").orNull == "true") "clang" else null

val configureNativeCore = tasks.register<Exec>("configureNativeCore") {
    val sourceDir = rootProject.projectDir
    val buildDir = nativeCoreBuildDir.get().asFile
    inputs.files(
        rootProject.file("CMakeLists.txt"),
        rootProject.file("core/CMakeLists.txt"),
        rootProject.file("core/include/openstage/stage_dsp.h"),
    )
    outputs.file(buildDir.resolve("build.ninja"))

    val args = mutableListOf(
        "cmake",
        "-S", sourceDir.absolutePath,
        "-B", buildDir.absolutePath,
        "-G", "Ninja",
        "-DOPENSTAGE_BUILD_TESTS=OFF",
        "-DOPENSTAGE_BUILD_LV2=OFF",
    )

    if (nativeCompilerOverride == "clang") {
        args += listOf(
            "-DCMAKE_C_COMPILER=clang",
            "-DCMAKE_CXX_COMPILER=clang++",
            "-DOPENSTAGE_FORCE_FETCH_SFIZZ=ON",
        )
    }

    commandLine(args)
}

val buildNativeCore = tasks.register<Exec>("buildNativeCore") {
    dependsOn(configureNativeCore)
    val buildDir = nativeCoreBuildDir.get().asFile
    val sourceDir = rootProject.projectDir
    inputs.files(
        rootProject.fileTree(sourceDir.resolve("core")) {
            include("src/**", "include/**", "CMakeLists.txt")
        },
        rootProject.fileTree(sourceDir.resolve("third_party")) {
            include("setBfree/**")
        },
    )
    outputs.file(nativeCoreLibDir.resolve("libopenstage.so"))
    commandLine(
        "cmake",
        "--build", buildDir.absolutePath,
        "--target", "openstage_core",
    )
}

kotlin {
    if (androidSdkAvailable) {
        androidTarget {
            compilerOptions {
                jvmTarget.set(JvmTarget.JVM_17)
            }
        }
    }

    linuxX64 {
        compilations.getByName("main") {
            cinterops {
                create("stageDsp") {
                    defFile(project.file("src/linuxX64Main/cinterop/stage_dsp.def"))
                    includeDirs(rootProject.file("core/include"))
                }
            }
        }
        binaries.all {
            linkerOpts(
                "-L${nativeCoreLibDir.absolutePath}",
                "-lopenstage",
                "-Wl,-rpath,${nativeCoreLibDir.absolutePath}",
            )
        }
    }

    sourceSets {
        commonMain.dependencies {
            implementation("org.jetbrains.kotlinx:kotlinx-serialization-json:1.9.0")
        }
        commonTest.dependencies {
            implementation(kotlin("test"))
        }
    }
}

if (androidSdkAvailable) {
    extensions.configure<com.android.build.gradle.LibraryExtension>("android") {
        namespace = "audio.openstage.shared"
        compileSdk = 35
        defaultConfig {
            minSdk = 24
        }
        compileOptions {
            sourceCompatibility = JavaVersion.VERSION_17
            targetCompatibility = JavaVersion.VERSION_17
        }
    }
}

tasks.withType<CInteropProcess>().configureEach {
    dependsOn(buildNativeCore)
}

tasks.matching { it.name.startsWith("link") && it.name.contains("LinuxX64") }.configureEach {
    dependsOn(buildNativeCore)
}
