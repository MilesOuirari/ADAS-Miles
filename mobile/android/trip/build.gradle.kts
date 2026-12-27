plugins { alias(libs.plugins.kotlin.jvm) }
kotlin { jvmToolchain(21); compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) } }
java { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
dependencies {
    api(project(":contracts"))
    testImplementation(libs.junit)
}

// Without this a cached result would hide that the real drives were not checked.
tasks.test { inputs.property("drives", providers.environmentVariable("MILES_DRIVES").orElse("")) }
