package com.visorcraft.sugar1toolbox.launch

import android.content.ComponentName
import android.content.Intent

data class LaunchTarget(
    val packageName: String,
    val component: ComponentName?,
)

fun resolveLaunchTarget(packageName: String, activityName: String?): LaunchTarget? {
    if (!validName(packageName)) return null
    if (activityName != null && !validName(activityName)) return null

    return LaunchTarget(
        packageName = packageName,
        component = activityName?.let { ComponentName(packageName, it) },
    )
}

fun buildLaunchIntent(target: LaunchTarget): Intent {
    val component = target.component
    return if (component != null) {
        Intent().setComponent(component)
    } else {
        Intent(Intent.ACTION_MAIN)
            .addCategory(Intent.CATEGORY_LAUNCHER)
            .setPackage(target.packageName)
    }
}

private fun validName(value: String): Boolean =
    value.isNotEmpty() && value.none { it == '/' || it.isWhitespace() }
