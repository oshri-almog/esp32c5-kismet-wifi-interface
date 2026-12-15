# The Android app's build environment: JDK 17, the Android SDK and NDK, and Gradle.
#
#   docker build -t esp32c5-kismet-android-build android/build-env
#   docker run --rm -v "$PWD:/src:ro" -v "$PWD/android/dist:/out" esp32c5-kismet-android-build \
#       sh /src/android/build-env/build.sh /src
#
# build.sh copies the sources to /work (WORK), so the read-only checkout is never written, fetches
# the native sources (libusb, librtlsdr, rtl_433, dump978, rs1729's decoders, the aircraft
# decoders and their libraries: every one is in native/sources.env) at the versions it pins, bundles the firmware builds it finds, runs the native decoders' tests
# on a PC build of them (gcc, and g++ for kr-aero) and the unit tests, and leaves the APK in /out. CI
# (.github/workflows/android.yml) runs the same build.sh on GitHub's Ubuntu runner instead.
FROM eclipse-temurin:17-jdk-jammy

RUN apt-get update \
 && apt-get install -y --no-install-recommends unzip git curl ca-certificates python3 rsync patch gcc g++ libc6-dev \
 && rm -rf /var/lib/apt/lists/*

ENV ANDROID_HOME=/opt/android-sdk
ENV ANDROID_SDK_ROOT=/opt/android-sdk
RUN mkdir -p $ANDROID_HOME/cmdline-tools \
 && curl -fsSL -o /tmp/clt.zip https://dl.google.com/android/repository/commandlinetools-linux-11076708_latest.zip \
 && unzip -q /tmp/clt.zip -d $ANDROID_HOME/cmdline-tools \
 && mv $ANDROID_HOME/cmdline-tools/cmdline-tools $ANDROID_HOME/cmdline-tools/latest \
 && rm /tmp/clt.zip
ENV PATH=$PATH:$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools

RUN yes | sdkmanager --licenses > /dev/null \
 && sdkmanager "platforms;android-35" "build-tools;35.0.0" "ndk;27.2.12479018" "cmake;3.22.1" "platform-tools" > /dev/null

# Only to write the Gradle wrapper; builds run ./gradlew
RUN curl -fsSL -o /tmp/gradle.zip https://services.gradle.org/distributions/gradle-8.11.1-bin.zip \
 && unzip -q /tmp/gradle.zip -d /opt \
 && ln -s /opt/gradle-8.11.1/bin/gradle /usr/local/bin/gradle \
 && rm /tmp/gradle.zip

ENV GRADLE_USER_HOME=/gradle-home
ENV WORK=/work
ENV OUT=/out
# The checkout is mounted and belongs to another user; git describe would refuse it
RUN git config --global --add safe.directory '*'
WORKDIR /work
