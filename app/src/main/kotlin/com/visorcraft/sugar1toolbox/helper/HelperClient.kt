package com.visorcraft.sugar1toolbox.helper

import java.io.BufferedReader
import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.InputStreamReader
import java.net.InetSocketAddress
import java.net.Socket

/**
 * Talks to the root helper over loopback.
 *
 * The helper writes its port and a shared token into this app's own files
 * directory at start. The app needs no SELinux rules and no root: it is an
 * ordinary network client that happens to talk to 127.0.0.1.
 *
 * Every failure surfaces as [IOException] or a null [readConf], so the UI can
 * say the helper is unreachable instead of crashing. That matters after a
 * reinstall, which wipes the conf file until the helper rewrites it.
 */
class HelperClient(private val confFile: File) {

    /** Null when the file is absent, unreadable, or missing a usable port or token. */
    fun readConf(): HelperConf? {
        if (!confFile.isFile) return null
        return try {
            val fields = confFile.readLines()
                .mapNotNull { line ->
                    val eq = line.indexOf('=')
                    if (eq <= 0) null else line.substring(0, eq) to line.substring(eq + 1)
                }
                .toMap()

            val port = fields["port"]?.toIntOrNull() ?: return null
            val token = fields["token"]?.takeIf { it.isNotEmpty() } ?: return null
            HelperConf(port, token)
        } catch (e: IOException) {
            null
        } catch (e: SecurityException) {
            null
        }
    }

    /** Sends one command and returns the helper's single response line. */
    @Throws(IOException::class)
    fun request(command: String, timeoutMs: Int = TIMEOUT_MS): String =
        open(command, timeoutMs).use { it.reply }

    /**
     * Sends one command and keeps the connection open.
     *
     * A fusion session belongs to the connection that started it: the helper
     * stops the session when this connection closes, so the app holds it for
     * as long as it wants the picture on the panels. [timeoutMs] is how long
     * the reply may take; starting a session builds a display and launches an
     * app, so it needs more than the short default the other commands get.
     */
    @Throws(IOException::class)
    fun open(command: String, timeoutMs: Int = TIMEOUT_MS): HelperConnection {
        val conf = readConf()
            ?: throw IOException("helper not reachable: no usable conf at ${confFile.path}")

        val socket = Socket()
        socket.connect(InetSocketAddress("127.0.0.1", conf.port), TIMEOUT_MS)
        socket.soTimeout = timeoutMs

        socket.getOutputStream().apply {
            write("${conf.token} $command\n".toByteArray(Charsets.UTF_8))
            flush()
        }

        val reply = try {
            BufferedReader(InputStreamReader(socket.getInputStream())).readLine()
                ?: throw IOException("helper closed the connection")
        } catch (e: IOException) {
            socket.close()
            throw e
        }
        return HelperConnection(socket, reply)
    }

    /** Convenience for the status poll. */
    @Throws(IOException::class)
    fun status(): HelperStatus = HelperStatusParser.parse(request("status"))

    private companion object {
        const val TIMEOUT_MS = 2000
    }
}

/**
 * One open conversation with the helper: the reply to the command that
 * opened it, and the socket the helper watches for the app going away.
 */
class HelperConnection(
    private val socket: Socket,
    val reply: String,
) : Closeable {
    override fun close() = socket.close()
}
