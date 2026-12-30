plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// One number for all platforms. Android wants a whole number that grows as well.
val appVersion = rootDir.resolve("../VERSION").readText().trim()
val versionNumber = appVersion.substringBefore('-').split('.').map(String::toInt).fold(0) { n, part -> n * 100 + part }

android {
    namespace = "org.helloidea.openremoteplay"
    compileSdk = 35
    ndkVersion = "27.2.12479018"
    defaultConfig {
        applicationId = "org.helloidea.openremoteplay"
        minSdk = 26  // Fire OS 7 is Android 9
        targetSdk = 35
        versionCode = versionNumber
        versionName = appVersion
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        externalNativeBuild { cmake { arguments += "-DANDROID_STL=c++_static" } }
    }
    // The key isn't in the repository: without one the package stays unsigned.
    val key = System.getenv("RELEASE_KEYSTORE").orEmpty()
    if (key.isNotEmpty()) signingConfigs.create("release") {
        storeFile = file(key)
        storePassword = System.getenv("RELEASE_KEYSTORE_PASSWORD")
        keyAlias = System.getenv("RELEASE_KEY_ALIAS")
        keyPassword = System.getenv("RELEASE_KEY_PASSWORD") ?: System.getenv("RELEASE_KEYSTORE_PASSWORD")
    }
    buildTypes {
        release {
            // C++ calls Kotlin by name, and there's little to save.
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("release")
        }
        // Emulated TVs are 32-bit.
        debug { ndk { abiFilters += "x86" } }
    }
    androidResources { generateLocaleConfig = true }
    externalNativeBuild { cmake { path = file("src/main/cpp/CMakeLists.txt"); version = "3.22.1" } }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    lint { abortOnError = true }
}
