plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("com.facebook.react")
}

react {
    autolinkLibrariesWithApp()
    // Bundle JS inside debug APK so standalone APK launches without needing Metro dev server
    debuggableVariants = listOf()
}

android {
    namespace = "com.vrheadmovement"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.vrheadmovement"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
    buildTypes {
        debug {
            // Embed JS bundle in debug APK too so standalone debug APK launches without Metro server
        }
        release {
            isMinifyEnabled = false
        }
    }
}

dependencies {
    implementation("com.facebook.react:react-android")
    implementation("com.facebook.react:hermes-android")
    implementation("io.github.webrtc-sdk:android:125.6422.07")
    testImplementation("junit:junit:4.13.2")
}
