import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    // AGP 9 has built-in Kotlin support, so org.jetbrains.kotlin.android is
    // not applied. Only the Compose compiler plugin is still needed.
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "com.visorcraft.sugar1toolbox"
    // The Compose BOM needs 37.1 or newer; 37 alone resolves to 37.0.
    compileSdk = 37
    compileSdkMinor = 2

    defaultConfig {
        applicationId = "com.visorcraft.sugar1toolbox"
        minSdk = 37
        targetSdk = 37
        // 26.12.9 is the ninth release of December 2026: year, month, and the
        // release number within that month. The code is the same three fields
        // packed so it always rises: 261209. It has to rise, because Android
        // refuses to install an APK over one with a lower code.
        versionCode = 261209
        versionName = "26.12.9"
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
    }
}

dependencies {
    implementation(libs.androidx.activity.compose)
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.material3)

    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
}
