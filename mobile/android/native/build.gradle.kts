plugins { alias(libs.plugins.android.library) }

val ortHeaders: Configuration by configurations.creating { isTransitive = false }
// The runtime's package holds headers and libraries: unpack both for CMake.
val ortDir = layout.buildDirectory.dir("ort")
val unpackOrt by tasks.registering(Copy::class) {
    from({ zipTree(ortHeaders.singleFile) }) { include("headers/**", "jni/**/libonnxruntime.so") }
    into(ortDir)
}

android {
    namespace = "com.adasmiles.engine"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    ndkVersion = "29.0.14206865"
    defaultConfig {
        minSdk = 26
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_shared", "-DMILES_ORT_PACKAGE=${ortDir.get().asFile}")
                targets += "miles"
            }
        }
        // x86_64 only for emulators; the released app is arm64.
        ndk { abiFilters += (providers.gradleProperty("miles.abis").orNull ?: "arm64-v8a").split(",") }
        consumerProguardFiles("consumer-rules.pro")
    }
    externalNativeBuild { cmake { path = file("../../core/CMakeLists.txt"); version = "3.31.6" } }
    // Tests of the real engine on the desktop: -Pmiles.desktop=<folder with libmiles.so built with -DMILES_JNI=ON>
    testOptions { unitTests {
        isReturnDefaultValues = true
        all { t -> providers.gradleProperty("miles.desktop").orNull?.let { t.jvmArgs("-Djava.library.path=$it"); t.systemProperty("miles.desktop", it) } }
    } }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
}

// CMake reads the unpacked headers while it configures.
tasks.configureEach {
    if (name.startsWith("configureCMake") || name.startsWith("buildCMake")) dependsOn(unpackOrt)
}

dependencies {
    api(project(":contracts"))
    ortHeaders(libs.onnxruntime.get().toString() + "@aar")
    implementation(libs.onnxruntime)
    testImplementation(libs.junit)
}
