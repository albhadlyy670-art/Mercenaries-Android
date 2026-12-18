plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.cb2.online"
    compileSdk = 34

    defaultConfig {
        applicationId = "com.cb2.online"
        minSdk = 29            // Vulkan 1.1 is part of Android 10 and up
        targetSdk = 34
        versionCode = 3
        versionName = "0.8.6-android"
        ndk { abiFilters += listOf("arm64-v8a") }   // the interpreter is built for 64-bit ARM phones
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_shared", "-DANDROID_ARM_NEON=ON")
                cppFlags += listOf()
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    // GLSL in src/main/shaders is compiled to SPIR-V by the Android Gradle plugin (shaderc) and packaged as
    // assets/shaders/<file name>.spv, which vk_renderer.cpp loads (shaders/hires.vert.spv, ...).
    buildFeatures {
        shaders = true
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            // sign with the debug key so the release build installs without setting up a keystore
            signingConfig = signingConfigs.getByName("debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    packaging { jniLibs { useLegacyPackaging = false } }
}

dependencies {
    implementation("androidx.documentfile:documentfile:1.0.1")
}
