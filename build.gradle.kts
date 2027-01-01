plugins {
    alias(libs.plugins.android.application) apply false
    alias(libs.plugins.kotlin.android) apply false
    alias(libs.plugins.kotlin.compose) apply false
}

tasks.register<Exec>("ktlintCheck") {
    group = "verification"
    description = "Run ktlint on Kotlin and Gradle Kotlin DSL sources."
    commandLine(
        "ktlint",
        "app/src/**/*.kt",
        "*.gradle.kts",
        "app/*.gradle.kts",
        "assets-graphics/*.gradle.kts",
        "assets-audio/*.gradle.kts",
    )
}
