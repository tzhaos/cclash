import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val keystorePropertiesFile = rootProject.file("keystore.properties")
val keystoreProperties = Properties().apply {
    if (keystorePropertiesFile.isFile) {
        keystorePropertiesFile.inputStream().use { load(it) }
    }
}
val releaseStorePath = keystoreProperties.getProperty("storeFile")?.trim().takeUnless { it.isNullOrEmpty() }
    ?: System.getenv("CCLASH_KEYSTORE_PATH")?.trim()
val releaseStorePassword = keystoreProperties.getProperty("storePassword")?.trim().takeUnless { it.isNullOrEmpty() }
    ?: System.getenv("CCLASH_KEYSTORE_PASSWORD")?.trim()
val releaseKeyAlias = keystoreProperties.getProperty("keyAlias")?.trim().takeUnless { it.isNullOrEmpty() }
    ?: System.getenv("CCLASH_KEY_ALIAS")?.trim()
val releaseKeyPassword = keystoreProperties.getProperty("keyPassword")?.trim().takeUnless { it.isNullOrEmpty() }
    ?: System.getenv("CCLASH_KEY_PASSWORD")?.trim()
val releaseStoreFile = releaseStorePath?.let { rootProject.file(it) }
val hasReleaseSigning = releaseStoreFile != null &&
    releaseStoreFile.isFile &&
    !releaseStorePassword.isNullOrEmpty() &&
    !releaseKeyAlias.isNullOrEmpty() &&
    !releaseKeyPassword.isNullOrEmpty()

val generatedCoreAssetsDir = layout.buildDirectory.dir("generated/cclashAssets")

val syncCoreGeoAssets = tasks.register<Sync>("syncCoreGeoAssets") {
    from(rootProject.file("../assets/core")) {
        include("geoip.metadb", "geosite.dat")
    }
    into(generatedCoreAssetsDir.map { it.dir("core") })
}

android {
    namespace = "dev.cclash.android"
    compileSdk = 36

    defaultConfig {
        applicationId = "dev.cclash.android"
        minSdk = 29
        targetSdk = 35
        versionCode = 6
        versionName = "0.2.4"
        resourceConfigurations += listOf("zh", "en")
    }

    splits {
        abi {
            isEnable = true
            reset()
            include("arm64-v8a", "x86_64")
            isUniversalApk = false
        }
    }

    signingConfigs {
        if (hasReleaseSigning) {
            create("release") {
                storeFile = releaseStoreFile
                storePassword = releaseStorePassword
                keyAlias = releaseKeyAlias
                keyPassword = releaseKeyPassword
            }
        }
    }

    buildTypes {
        debug {
            isMinifyEnabled = false
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            signingConfig = if (hasReleaseSigning) {
                signingConfigs.getByName("release")
            } else {
                signingConfigs.getByName("debug")
            }
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    packaging {
        dex {
            // DEFLATE-compress classes.dex to keep release APK strictly < 10 MiB while
            // retaining full embedded geoip.metadb + geosite.dat.
            useLegacyPackaging = true
        }
        jniLibs {
            // All .so binaries retain mandatory ELF PT_LOAD align 16384 (Android 15 16KB compliant
            // upon extraction), while DEFLATE compression cuts APK distribution size significantly.
            useLegacyPackaging = true
        }
        resources {
            excludes += setOf(
                "META-INF/*.version",
                "META-INF/*.kotlin_module",
                "META-INF/LICENSE*",
                "META-INF/NOTICE*",
                "META-INF/AL2.0",
                "META-INF/LGPL2.1",
                "DebugProbesKt.bin",
                "kotlin/**/*.kotlin_builtins",
                "kotlin-tooling-metadata.json"
            )
        }
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(generatedCoreAssetsDir)
        }
    }
}

tasks.named("preBuild") {
    dependsOn(syncCoreGeoAssets)
}

dependencies {
    implementation("com.caverock:androidsvg-aar:1.4")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("com.google.android.material:material:1.12.0")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("com.google.zxing:core:3.5.3")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.9.0")
}
