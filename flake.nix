{
  description = "openstage — reproducible C++20 audio development environment";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      supportedSystems = [ "x86_64-linux" "aarch64-linux" ];
      lib = nixpkgs.lib;
      eachSystem = f:
        lib.genAttrs supportedSystems
          (system:
            let
              pkgs = import nixpkgs {
                inherit system;
                config = {
                  # The Android SDK packages are unfree and require license acceptance.
                  allowUnfree = true;
                  android_sdk.accept_license = true;
                };
              };
            in
            f system pkgs);
    in
    {
      devShells = eachSystem (system: pkgs:
        let
          # Android build tools are x86_64 Linux binaries. Other systems still
          # get the C++/Kotlin/Native environment without an Android target.
          #
          # Keep the NDK version in sync with `ndkVersion` in
          # android/build.gradle.kts and the CMake version with
          # `externalNativeBuild.cmake.version`.
          androidNdkVersion = "27.3.13750724";
          androidCmakeVersion = "3.22.1";
          androidSdk =
            if pkgs.stdenv.hostPlatform.isx86_64 && pkgs.stdenv.hostPlatform.isLinux then
              (pkgs.androidenv.composeAndroidPackages {
                platformVersions = [ "35" ];
                buildToolsVersions = [ "35.0.0" ];
                includeEmulator = false;
                includeSystemImages = false;
                includeNDK = true;
                ndkVersions = [ androidNdkVersion ];
                includeSources = false;
                includeCmake = true;
                cmakeVersions = [ androidCmakeVersion ];
              }).androidsdk
            else
              null;
        in
        {
          default = pkgs.mkShell ({
            packages = with pkgs; [
              gcc
              clang
              cmake
              ninja
              pkg-config
              git
              gdb
              sfizz
              lv2
              lv2lint
              libsndfile
              jack2
              pipewire
              pipewire.jack
              temurin-bin-25
              gradle_9
            ] ++ lib.optional (androidSdk != null) androidSdk;

            # Kotlin/Native compiler libraries loaded from the JVM need libstdc++.
            LD_LIBRARY_PATH = pkgs.lib.makeLibraryPath [
              pkgs.stdenv.cc.cc.lib
              pkgs.zlib
            ];

            shellHook = ''
              echo "openstage dev shell"
              echo "  compiler: $(c++ --version | head -n 1)"
              echo "  cmake:    $(cmake --version | head -n 1)"
              echo "  ninja:    $(ninja --version)"
              echo "  java:     $(java -version 2>&1 | head -n 1)"
              echo "  gradle:   $(gradle --version | grep Gradle | head -n 1)"
              echo "  android:  ''${ANDROID_HOME:-not configured}"
              echo "  ndk:      ''${ANDROID_NDK_HOME:-not configured}"
              echo "  build:    cmake -B build -G Ninja -DOPENSTAGE_ENABLE_SANITIZERS=ON"
              echo "  kotlin:   ./gradlew :shared:allTests"
              echo "  android:  ./gradlew :android:assembleDebug"
            '';
          } // lib.optionalAttrs (androidSdk != null) {
            ANDROID_HOME = "${androidSdk}/libexec/android-sdk";
            ANDROID_SDK_ROOT = "${androidSdk}/libexec/android-sdk";
            ANDROID_NDK_HOME = "${androidSdk}/libexec/android-sdk/ndk/${androidNdkVersion}";
            ANDROID_NDK_ROOT = "${androidSdk}/libexec/android-sdk/ndk/${androidNdkVersion}";
          });
        });

      packages = eachSystem (system: pkgs: {
        default = pkgs.stdenv.mkDerivation {
          pname = "openstage";
          version = "0.1.0";
          src = self;
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config git ];
          buildInputs = with pkgs; [ sfizz libsndfile jack2 lv2 ];
          cmakeFlags = [ "-DOPENSTAGE_BUILD_TESTS=OFF" ];
          meta = with pkgs.lib; {
            description = "Open-source stage keyboard and DSP engine";
            license = licenses.gpl3Plus;
            platforms = supportedSystems;
          };
        };
      });
    };
}
