package com.visorcraft.sugar1toolbox.helper

import android.content.ContentProvider
import android.content.ContentValues
import android.content.pm.PackageManager
import android.database.Cursor
import android.net.Uri
import android.os.Bundle
import java.io.File

/**
 * Strictly scoped IPC bridge allowing the bundled dual-screen launcher
 * (Ghost Galleon, verified by package name and pinned release signing
 * certificate) to request focus transfer between internal displays 0 and 1.
 *
 * No arbitrary helper commands and no helper token ever cross this boundary.
 */
class DisplayFocusProvider : ContentProvider() {

    override fun onCreate(): Boolean = true

    override fun call(method: String, arg: String?, extras: Bundle?): Bundle? {
        if (method != DisplayFocusAuth.METHOD_FOCUS_DISPLAY) return null
        val ctx = context ?: return null
        val caller = callingPackage
        val authorized = DisplayFocusAuth.isCallerAuthorized(
            callingPackage = caller,
            selfPackage = ctx.packageName,
            hasPinnedCert = { pkg, sha256Hex ->
                runCatching {
                    ctx.packageManager.hasSigningCertificate(
                        pkg,
                        DisplayFocusAuth.hexToBytes(sha256Hex),
                        PackageManager.CERT_INPUT_SHA256,
                    )
                }.getOrDefault(false)
            },
        )
        if (!authorized) {
            throw SecurityException("Unauthorized display focus caller: $caller")
        }

        val displayId = parseFocusDisplayArg(arg) ?: return Bundle().apply {
            putBoolean(DisplayFocusAuth.KEY_OK, false)
        }

        val ok = runCatching {
            val client = HelperClient(File(ctx.filesDir, "helper.conf"))
            val reply = client.request("focus-display $displayId")
            !HelperReply.isError(reply)
        }.getOrDefault(false)

        return Bundle().apply {
            putBoolean(DisplayFocusAuth.KEY_OK, ok)
        }
    }

    override fun query(
        uri: Uri,
        projection: Array<out String>?,
        selection: String?,
        selectionArgs: Array<out String>?,
        sortOrder: String?,
    ): Cursor? = null

    override fun getType(uri: Uri): String? = null

    override fun insert(uri: Uri, values: ContentValues?): Uri? = null

    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0

    override fun update(
        uri: Uri,
        values: ContentValues?,
        selection: String?,
        selectionArgs: Array<out String>?,
    ): Int = 0
}
