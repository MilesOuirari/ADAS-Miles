import java.util.Properties

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

// Release signing: keystore.properties (never in git) with file, password, alias, keyPassword.
val signing = Properties().apply {
    rootProject.file("keystore.properties").takeIf { it.exists() }?.inputStream()?.use { load(it) }
}

android {
    namespace = "com.adasmiles.app"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    ndkVersion = "29.0.14206865"            // strips libmiles.so
    defaultConfig {
        applicationId = "com.adasmiles.app"
        minSdk = 26
        targetSdk = 36
        versionCode = 1
        versionName = "1.0.0"
        // Same list as in :native, otherwise the app would install on phones it cannot run on.
        ndk { abiFilters += (providers.gradleProperty("miles.abis").orNull ?: "arm64-v8a").split(",") }
    }
    androidResources { localeFilters += listOf("en", "de") }
    signingConfigs {
        if (signing.isNotEmpty()) create("release") {
            storeFile = rootProject.file(signing.getProperty("file"))
            storePassword = signing.getProperty("password")
            keyAlias = signing.getProperty("alias")
            keyPassword = signing.getProperty("keyPassword")
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.findByName("release")
        }
    }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    buildFeatures { compose = true; buildConfig = true }
    // Models are read straight from the package, so they must stay uncompressed.
    androidResources { noCompress += listOf("onnx") }
    // The Java interface of the runtime is not used, only its C++ library.
    packaging { jniLibs { excludes += "**/libonnxruntime4j_jni.so" } }
    // -Pmiles.desktop: see :native. With it the whole app runs in a test.
    testOptions { unitTests {
        isIncludeAndroidResources = true
        isReturnDefaultValues = true
        all { t -> t.maxHeapSize = "1536m"; providers.gradleProperty("miles.desktop").orNull?.let { t.jvmArgs("-Djava.library.path=$it"); t.systemProperty("miles.desktop", it) } }
    } }
    sourceSets["main"].assets.srcDirs("src/main/assets", "../../models/bundled")
}

dependencies {
    implementation(project(":drive"))
    implementation(project(":native"))
    implementation(project(":ui"))
    implementation(project(":trip"))
    implementation(platform(libs.compose.bom))
    implementation(libs.androidx.core)
    implementation(libs.activity.compose)
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.lifecycle.runtime.compose)
    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
    testImplementation(libs.androidx.test.junit)
    testImplementation(platform(libs.compose.bom))
    testImplementation(libs.compose.test)
    testImplementation(libs.lifecycle.service)
}
