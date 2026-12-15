plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// The app's version follows the repository's: KR_VERSION_NAME and KR_VERSION_CODE from the build
// (build-env/build.sh sets them from git describe), or a development version.
val versionNameFromBuild = System.getenv("KR_VERSION_NAME") ?: "0.1.0-dev"
val versionCodeFromBuild = System.getenv("KR_VERSION_CODE")?.toIntOrNull() ?: 1

android {
    namespace = "io.github.oshrialmog.kismetremote"
    compileSdk = 35

    defaultConfig {
        applicationId = "io.github.oshrialmog.kismetremote"
        minSdk = 26
        targetSdk = 34
        versionCode = versionCodeFromBuild
        versionName = versionNameFromBuild
        ndk {
            // native/build-native.sh builds these; ABIS there must match
            abiFilters += listOf("arm64-v8a")
        }
    }

    signingConfigs {
        // A release signed with the debug key unless a keystore is given: the app is sideloaded
        create("release") {
            val ks = System.getenv("KR_KEYSTORE")
            if (ks != null) {
                storeFile = file(ks)
                storePassword = System.getenv("KR_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("KR_KEY_ALIAS")
                keyPassword = System.getenv("KR_KEY_PASSWORD")
            } else {
                val debug = getByName("debug")
                storeFile = debug.storeFile
                storePassword = debug.storePassword
                keyAlias = debug.keyAlias
                keyPassword = debug.keyPassword
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    sourceSets["main"].jniLibs.srcDirs("../native/out/jniLibs")
    // The bundled firmware (build-env/bundle-firmware.sh), when there is any, and the licence
    // notice and texts native/build-native.sh copies from the native sources (assets/licenses)
    sourceSets["main"].assets.srcDirs("src/main/assets", "firmware-assets", "../native/out/assets")

    packaging {
        // librtl_433.so is a program the app runs: it has to be on disk, not inside the APK
        jniLibs.useLegacyPackaging = true
    }

    testOptions {
        unitTests.isReturnDefaultValues = true
    }
}

// The PC builds of the native parts and their recordings (native/test/run-native-tests.sh): the
// end-to-end tests run the app's decoder framework on them, and are skipped when they are not there
tasks.withType<Test>().configureEach {
    val host = (project.findProperty("kr.hostdir") as String?)?.let { file(it) } ?: rootProject.file("native/build/host")
    if (host.isDirectory) systemProperty("kr.hostdir", host.absolutePath)
    // iridium-sniffer's --kr-json lines of the PC build on recordings (IridiumContractTest): the
    // native tests' (native/build/host/iridium), or a directory of them given as kr.iridiumdir
    val iridium = (project.findProperty("kr.iridiumdir") as String?)?.let { file(it) } ?: File(host, "iridium")
    if (iridium.isDirectory) systemProperty("kr.iridiumdir", iridium.absolutePath)
    // The native I/Q writer built for the PC as a JNI library (native/test/jni_host.c), which the
    // app's own Kotlin loads as libkrnative.so: its tests run over the real native code
    val jni = File(host, "jni")
    if (File(jni, "libkrnative.so").isFile) jvmArgs("-Djava.library.path=${jni.absolutePath}")
    // The licence files the APK carries, and what they must cover (LicencesTest); the APKs built,
    // whose every file the notice must name
    systemProperty("kr.nativedir", rootProject.file("native").absolutePath)
    systemProperty("kr.appdir", projectDir.absolutePath)
    systemProperty("kr.apkdir", layout.buildDirectory.dir("outputs/apk").get().asFile.absolutePath)
    // an APK asked for in the same run is packaged first, so that LicencesTest reads that one
    mustRunAfter("packageDebug", "packageRelease")
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.12.01")
    implementation(composeBom)
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-tooling-preview")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")

    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20240303")
}
