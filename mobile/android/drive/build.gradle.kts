plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.ksp)
    alias(libs.plugins.kotlin.serialization)
}

android {
    namespace = "com.adasmiles.drive"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    defaultConfig { minSdk = 26 }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    testOptions {
        unitTests.isIncludeAndroidResources = true
        // The migration test builds every old database version from its exported schema.
        unitTests.all { it.systemProperty("miles.schemas", "$projectDir/schemas") }
    }
}
ksp { arg("room.schemaLocation", "$projectDir/schemas") }
dependencies {
    api(project(":contracts"))
    // Sources of the 3D view (live, demo, recorded) are part of the interface to the app.
    api(project(":native"))
    implementation(project(":pack"))
    implementation(project(":trip"))
    implementation(libs.androidx.core)
    implementation(libs.coroutines.android)
    implementation(libs.serialization.json)
    implementation(libs.lifecycle.service)
    implementation(libs.camera.core)
    implementation(libs.camera.camera2)
    implementation(libs.camera.lifecycle)
    implementation(libs.room.runtime)
    implementation(libs.room.ktx)
    ksp(libs.room.compiler)
    implementation(libs.datastore)
    // Which way up a photo is; part of the app anyway because of CameraX.
    implementation(libs.exifinterface)
    implementation(libs.billing)
    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
    testImplementation(libs.coroutines.test)
    testImplementation(libs.androidx.test.junit)
}
