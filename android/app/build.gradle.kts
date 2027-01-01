plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.serialization")
}

// Постоянный ключ подписи приходит из переменных окружения (см. README). Без
// него APK подписывается отладочным ключом: установить можно, но ключ на каждой
// машине свой, и обновить такую установку сборкой с другой машины не получится.
val releaseKeystore: String? = System.getenv("PINKCAM_KEYSTORE")?.takeIf { it.isNotBlank() }

android {
    namespace = "com.pinkcam.app"
    compileSdk = 34

    defaultConfig {
        applicationId = "com.pinkcam.app"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "0.1.0"
    }

    buildFeatures { compose = true }
    composeOptions { kotlinCompilerExtensionVersion = "1.5.14" }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }

    signingConfigs {
        if (releaseKeystore != null) {
            create("release") {
                storeFile = file(releaseKeystore)
                storePassword = System.getenv("PINKCAM_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("PINKCAM_KEY_ALIAS")
                keyPassword = System.getenv("PINKCAM_KEYSTORE_PASSWORD")
            }
        }
    }

    buildTypes {
        release {
            signingConfig = signingConfigs.getByName(if (releaseKeystore != null) "release" else "debug")
            isMinifyEnabled = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.activity:activity-compose:1.9.1")
    implementation("androidx.compose.ui:ui:1.6.8")
    implementation("androidx.compose.material3:material3:1.2.1")
    implementation("androidx.camera:camera-core:1.3.4")
    implementation("androidx.camera:camera-camera2:1.3.4")
    implementation("androidx.camera:camera-lifecycle:1.3.4")
    implementation("androidx.camera:camera-view:1.3.4")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.8.1")
    implementation("org.jetbrains.kotlinx:kotlinx-serialization-json:1.6.3")
    testImplementation("junit:junit:4.13.2")
    // Подключить для честной сегментации фона (см. docs/ARCHITECTURE.md):
    // implementation("com.google.mediapipe:tasks-vision:0.10.14")
}
