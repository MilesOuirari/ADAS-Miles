plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.kotlin.compose)
    alias(libs.plugins.roborazzi)
}

android {
    namespace = "com.adasmiles.ui"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    defaultConfig { minSdk = 26 }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    buildFeatures { compose = true }
    testOptions {
        unitTests.isIncludeAndroidResources = true
        unitTests.all {
            it.maxHeapSize = "2g"
            // Real text and shadows in the pictures.
            it.systemProperty("robolectric.pixelCopyRenderMode", "hardware")
            // -Pscreens=<folder> also writes every picture that the tests look at.
            providers.gradleProperty("only").orNull?.let { shots -> it.systemProperty("miles.only", shots) }
            providers.gradleProperty("screens").orNull?.let { folder -> it.systemProperty("miles.screens", folder); it.outputs.dir(folder) }
        }
    }
}
dependencies {
    api(project(":contracts"))
    implementation(project(":trip"))
    implementation(platform(libs.compose.bom))
    implementation(libs.androidx.core)
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.compose.material3)
    implementation(libs.compose.tooling.preview)
    debugImplementation(libs.compose.tooling)
    debugImplementation(libs.compose.test.manifest)
    implementation(libs.activity.compose)
    implementation(libs.lifecycle.runtime.compose)
    implementation(libs.lifecycle.viewmodel.compose)
    implementation(libs.navigation.compose)
    testImplementation(platform(libs.compose.bom))
    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
    testImplementation(libs.roborazzi)
    testImplementation(libs.roborazzi.compose)
    testImplementation(libs.compose.test)
    testImplementation(libs.coroutines.test)
    testImplementation(libs.androidx.test.junit)
}
