plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.mspdash.tablet"
    compileSdk = 34
    defaultConfig {
        applicationId = "com.mspdash.tablet"
        minSdk = 28          // Android 9: the Lenovo Tab M10 FHD Plus (TB-X606F) ships with it
        targetSdk = 34
        versionCode = 2
        versionName = "t2"
    }
    signingConfigs {
        // A fixed debug key in the repo, so every build (CI or GaragePC) installs over the last one without
        // uninstalling (and losing the logs). Not a secret: the app is sideloaded, never on the Play Store.
        getByName("debug") {
            storeFile = rootProject.file("debug.keystore")
            storePassword = "android"; keyAlias = "androiddebugkey"; keyPassword = "android"
        }
    }
    buildTypes {
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug")
        }
    }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17" }
}

dependencies { implementation(project(":core")) }
