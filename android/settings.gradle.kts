// MSP-DASH tablet app (Android). See android/README.md.
pluginManagement {
    repositories { google(); mavenCentral(); gradlePluginPortal() }
}
dependencyResolutionManagement {
    repositories { google(); mavenCentral() }
}
rootProject.name = "msp-dash-tablet"
include(":core", ":app")
