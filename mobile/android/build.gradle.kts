plugins {
    alias(libs.plugins.android.application) apply false
    alias(libs.plugins.android.library) apply false
    alias(libs.plugins.kotlin.jvm) apply false
    alias(libs.plugins.kotlin.compose) apply false
    alias(libs.plugins.kotlin.serialization) apply false
    alias(libs.plugins.ksp) apply false
    alias(libs.plugins.roborazzi) apply false
}

// MILES_BUILD=<folder> keeps build output outside the source tree.
System.getenv("MILES_BUILD")?.let { root ->
    allprojects { layout.buildDirectory.set(file("$root/${if (path == ":") "root" else name}")) }
}
