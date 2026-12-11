package com.visorcraft.sugar1toolbox.launch

import android.content.ComponentName
import android.content.Intent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class LauncherTest {

    @Test
    fun explicitActivityResolvesToThatComponent() {
        val target = resolveLaunchTarget("com.example.game", "com.example.game.MainActivity")

        assertEquals(
            ComponentName("com.example.game", "com.example.game.MainActivity"),
            target?.component,
        )
    }

    @Test
    fun missingActivityResolvesToThePackageLauncher() {
        val target = resolveLaunchTarget("com.example.game", null)

        assertEquals("com.example.game", target?.packageName)
        assertNull(target?.component)
        val intent = buildLaunchIntent(target!!)
        assertEquals(Intent.ACTION_MAIN, intent.action)
        assertTrue(intent.categories.contains(Intent.CATEGORY_LAUNCHER))
        assertEquals("com.example.game", intent.`package`)
    }

    @Test
    fun malformedPackageNamesDoNotResolve() {
        for (packageName in listOf("", "com.example/game", "com.example game")) {
            assertNull(packageName, resolveLaunchTarget(packageName, null))
        }
    }

    @Test
    fun malformedActivityNamesDoNotResolve() {
        for (activityName in listOf("", "com.example/game/Main", "com.example.Main Activity")) {
            assertNull(activityName, resolveLaunchTarget("com.example.game", activityName))
        }
    }

    @Test
    fun explicitActivityBuildsAnIntentForExactlyThatComponent() {
        val target = resolveLaunchTarget("com.example.game", ".MainActivity")!!

        val intent = buildLaunchIntent(target)

        assertEquals(ComponentName("com.example.game", ".MainActivity"), intent.component)
    }
}
