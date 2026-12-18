package com.cb2.online

import android.content.res.AssetManager
import android.view.Surface
import java.net.HttpURLConnection
import java.net.URL

/** The native game (libcb2android.so). The C++ side is app/src/main/cpp/jni_bridge.cpp. */
object NativeBridge {
    init { System.loadLibrary("cb2android") }

    fun interface Progress { fun onProgress(done: Long, total: Long) }
    fun interface ExitListener { fun onExit(code: Int, message: String) }

    const val EXIT_QUIT = 0
    const val EXIT_MAIN_MENU = 1
    const val EXIT_ERROR = 2

    @Volatile var exitListener: ExitListener? = null

    @JvmStatic external fun init(assets: AssetManager)
    @JvmStatic external fun installedReleases(root: String): Int            // bit 0 American (NTSC-U), bit 1 European (PAL)
    @JvmStatic external fun importDisc(path: String, root: String, expect: Int, progress: Progress?): String                 // "OK\t<id>\t<files>\t<bytes>" or "ERR\t<msg>"
    @JvmStatic external fun importDiscFd(fd: Int, root: String, expect: Int, displayName: String, progress: Progress?): String   // same, or "FALLBACK\t<reason>"
    @JvmStatic external fun startGame(
        root: String, region: String, scale: Int, online: Boolean, name: String, room: String, password: String,
        rendezvous: String, directory: String, seedsCsv: String, joinViaDirectory: Boolean,
        controlsOpacity: Float, controlsSize: Float, touchControls: Boolean, fill: Int
    ): Boolean
    @JvmStatic external fun stopGame()
    @JvmStatic external fun isRunning(): Boolean
    @JvmStatic external fun setSurface(surface: Surface?)
    @JvmStatic external fun setAppPaused(paused: Boolean)
    @JvmStatic external fun touch(ids: IntArray, xs: FloatArray, ys: FloatArray, count: Int)
    @JvmStatic external fun key(glfwKey: Int, action: Int)
    @JvmStatic external fun gamepad(buttons: BooleanArray?, axes: FloatArray?, connected: Boolean)
    @JvmStatic external fun back()
    @JvmStatic external fun browseStart(rendezvous: String, directory: String)
    @JvmStatic external fun browseStop()
    @JvmStatic external fun browseRooms(): Array<String>   // "name \t players \t locked \t endpoints \t rendezvous"

    /** Called from native code (the lobby directory client): one HTTP request. Returns "status\nbody", or null when nothing answered. */
    @JvmStatic fun httpRequest(method: String, url: String, body: String): String? {
        return try {
            val c = URL(url).openConnection() as HttpURLConnection
            c.requestMethod = method
            c.connectTimeout = 4000
            c.readTimeout = 6000
            c.setRequestProperty("Accept", "application/json")
            if (body.isNotEmpty()) {
                c.doOutput = true
                c.setRequestProperty("Content-Type", "application/json")
                c.outputStream.use { it.write(body.toByteArray()) }
            }
            val code = c.responseCode
            val stream = if (code >= 400) c.errorStream else c.inputStream
            val text = stream?.use { s ->
                val buf = ByteArray(64 * 1024)
                var n = 0
                while (n < buf.size) { val r = s.read(buf, n, buf.size - n); if (r <= 0) break; n += r }
                String(buf, 0, n)
            } ?: ""
            c.disconnect()
            "$code\n$text"
        } catch (e: Exception) {
            null
        }
    }

    /** Called from the game thread when the game ends. */
    @JvmStatic fun onGameExit(code: Int, message: String) { exitListener?.onExit(code, message) }
}
