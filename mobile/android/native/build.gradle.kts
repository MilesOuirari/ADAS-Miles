import javax.inject.Inject

plugins { alias(libs.plugins.android.library) }

val litertLibrary: Configuration by configurations.creating { isTransitive = false }
// The package of the runtime holds the library that CMake needs.
val litertDir = layout.buildDirectory.dir("litert")
val unpackLitert by tasks.registering(Copy::class) {
    from({ zipTree(litertLibrary.singleFile) }) { include("jni/**/libLiteRt.so") }
    into(litertDir)
}
/** The texts that the makers of the runtime want to go along with their libraries, as assets/notices. */
abstract class CollectNotices @Inject constructor(private val files: FileSystemOperations, private val archives: ArchiveOperations) : DefaultTask() {
    @get:InputFiles @get:PathSensitive(PathSensitivity.NAME_ONLY) abstract val packages: ConfigurableFileCollection
    @get:OutputDirectory abstract val to: DirectoryProperty

    @TaskAction fun collect() {
        files.delete { delete(to) }
        for (p in packages) files.copy {
            from(archives.zipTree(p)) { include("THIRD_PARTY_NOTICE.txt", "NOTICE.txt"); rename { "${p.nameWithoutExtension}.txt" } }
            into(to.dir("notices"))
        }
    }
}
val noticed: Configuration by configurations.creating { isTransitive = false }
val collectNotices = tasks.register<CollectNotices>("collectNotices") { packages.from(noticed) }
androidComponents.onVariants { it.sources.assets?.addGeneratedSourceDirectory(collectNotices, CollectNotices::to) }

// The libraries for the NPU of Qualcomm come under a licence of their own, see docs/acceleration.md.
val qualcomm = providers.gradleProperty("miles.qualcomm").orNull != "false"

android {
    namespace = "com.adasmiles.engine"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    ndkVersion = "29.0.14206865"
    defaultConfig {
        minSdk = 26
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_shared", "-DMILES_LITERT_PACKAGE=${litertDir.get().asFile}")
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

// CMake looks for the unpacked library while it configures.
tasks.configureEach {
    if (name.startsWith("configureCMake") || name.startsWith("buildCMake")) dependsOn(unpackLitert)
}

dependencies {
    api(project(":contracts"))
    litertLibrary(libs.litert.runtime.get().toString() + "@aar")
    // Only their native libraries are used, so nothing they would bring along.
    implementation(libs.litert.runtime) { isTransitive = false }
    implementation(libs.litert.gpu) { isTransitive = false }
    implementation(libs.litert.mediatek) { isTransitive = false }
    if (qualcomm) {
        implementation(libs.litert.qualcomm) { isTransitive = false }
        implementation(libs.qnn) { isTransitive = false }
    }
    for (l in listOf(libs.litert.runtime, libs.litert.mediatek) + if (qualcomm) listOf(libs.litert.qualcomm, libs.qnn) else emptyList()) noticed(l.get().toString() + "@aar")
    testImplementation(libs.junit)
}
