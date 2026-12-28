import java.util.Properties
import javax.inject.Inject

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
        versionCode = 2
        versionName = "1.0.1"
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
    packaging { jniLibs {
        // The NPU loads its part from a file, so the libraries must lie outside of the package.
        useLegacyPackaging = true
        // Signed for the NPU, and not ours: they stay as they came.
        keepDebugSymbols += listOf("**/libQnn*.so", "**/libLiteRt*.so")
        // Of the package for Qualcomm only what networks on the NPU need: 5 MB for every generation of the NPU.
        // -Pmiles.hexagon=79 makes a smaller app for one phone. See docs/acceleration.md.
        val hexagon = (providers.gradleProperty("miles.hexagon").orNull ?: "69,73,75,79,81").split(",")
        excludes += (listOf(68, 69, 73, 75, 79, 81, 85).filter { "$it" !in hexagon }.flatMap { listOf("HtpV${it}Skel", "HtpV${it}Stub") } +
            listOf("Dsp", "DspV66Skel", "DspV66Stub", "Gpu")).map { "**/libQnn$it.so" }
    } }
    // -Pmiles.desktop: see :native. With it the whole app runs in a test.
    testOptions { unitTests {
        isIncludeAndroidResources = true
        isReturnDefaultValues = true
        all { t -> t.maxHeapSize = "1536m"; providers.gradleProperty("miles.desktop").orNull?.let { t.jvmArgs("-Djava.library.path=$it"); t.systemProperty("miles.desktop", it) } }
    } }
}

/** The files of a network share their weights: together they take a third of their size. ModelStore unpacks them. */
abstract class PackNetworks @Inject constructor(private val run: ExecOperations) : DefaultTask() {
    @get:InputFiles @get:PathSensitive(PathSensitivity.NAME_ONLY) abstract val networks: ConfigurableFileCollection
    @get:Classpath abstract val packer: ConfigurableFileCollection
    @get:OutputDirectory abstract val to: DirectoryProperty

    @TaskAction fun pack() {
        run.javaexec {
            classpath = packer
            mainClass = "com.adasmiles.pack.Packer"
            maxHeapSize = "768m"
            args(to.get().asFile.path)
            args(networks.map { it.path })
        }
    }
}

val packer = configurations.create("packer") { isCanBeConsumed = false }
val packNetworks = tasks.register<PackNetworks>("packNetworks") {
    // yolox_s is a part of users and lies there only to compare them.
    networks.from(fileTree(layout.projectDirectory.dir("../../models/bundled")) { include("*.tflite"); exclude("yolox_s.*") })
    packer.from(configurations["packer"])
}
androidComponents.onVariants { it.sources.assets?.addGeneratedSourceDirectory(packNetworks, PackNetworks::to) }

dependencies {
    packer(project(":pack"))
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
