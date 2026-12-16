package com.cb2.online

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.text.InputType
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.FileOutputStream
import kotlin.concurrent.thread

/**
 * One activity: the home screen, the disc import, the online lobby and the game itself (a SurfaceView the native Vulkan
 * renderer draws into). The game runs on a native thread; this class only forwards the surface and the input.
 */
class MainActivity : Activity(), SurfaceHolder.Callback, NativeBridge.ExitListener {
    private val ui = Handler(Looper.getMainLooper())
    private val prefs by lazy { getSharedPreferences("cb2", MODE_PRIVATE) }
    private lateinit var content: FrameLayout
    private var surfaceView: SurfaceView? = null
    private var inGame = false
    private var browsing = false
    private var roomsList: LinearLayout? = null
    private var importWanted = 0          // 0 any release, 1 American, 2 European: what the next picked file is expected to be
    private val rootDir: String get() = filesDir.absolutePath

    // game pad state, sent to the game as a whole
    private val padButtons = BooleanArray(15)
    private val padAxes = FloatArray(6)
    private var padConnected = false

    private val reqDisc = 101
    private val reqFolder = 102

    // ------------------------------------------------------------------------------------------------ life cycle

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        NativeBridge.init(assets)
        NativeBridge.exitListener = this
        content = FrameLayout(this)
        content.setBackgroundColor(BG)
        setContentView(content)
        hideSystemBars()
        showHome()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    override fun onPause() {
        super.onPause()
        if (inGame) NativeBridge.setAppPaused(true)   // the game opens its menu and stops
        stopBrowsing()
    }

    override fun onResume() {
        super.onResume()
        if (inGame) NativeBridge.setAppPaused(false)
        else if (roomsList != null) startBrowsing()
    }

    override fun onDestroy() {
        super.onDestroy()
        NativeBridge.exitListener = null
        if (isFinishing) NativeBridge.stopGame()
    }

    @Suppress("DEPRECATION")
    private fun hideSystemBars() {
        if (Build.VERSION.SDK_INT >= 30) {
            window.insetsController?.let {
                it.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
                it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN)
        }
    }

    // ------------------------------------------------------------------------------------------------ small view helpers

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun screen(build: LinearLayout.() -> Unit) {
        stopBrowsing()
        roomsList = null
        content.removeAllViews()
        val col = LinearLayout(this)
        col.orientation = LinearLayout.VERTICAL
        col.setPadding(dp(28), dp(18), dp(28), dp(18))
        col.build()
        val scroll = ScrollView(this)
        scroll.isFillViewport = true
        scroll.addView(col, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        content.addView(scroll, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
    }

    private fun LinearLayout.title(text: String) {
        addView(TextView(context).apply { this.text = text; textSize = 26f; setTextColor(ORANGE); typeface = Typeface.DEFAULT_BOLD; setPadding(0, 0, 0, dp(6)) })
    }

    private fun LinearLayout.label(text: String, size: Float = 15f, color: Int = FG): TextView {
        val t = TextView(this.context).apply { this.text = text; textSize = size; setTextColor(color); setPadding(0, dp(4), 0, dp(4)) }
        addView(t)
        return t
    }

    private fun LinearLayout.button(text: String, onClick: () -> Unit): Button {
        val b = Button(this.context).apply {
            this.text = text
            isAllCaps = false
            setTextColor(Color.WHITE)
            setBackgroundColor(BUTTON)
            setOnClickListener { onClick() }
        }
        val lp = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)
        lp.setMargins(0, dp(5), 0, dp(5))
        addView(b, lp)
        return b
    }

    private fun LinearLayout.field(hint: String, key: String, def: String = "", password: Boolean = false): EditText {
        val e = EditText(this.context).apply {
            this.hint = hint
            setText(prefs.getString(key, def))
            setTextColor(Color.WHITE)
            setHintTextColor(Color.GRAY)
            setSingleLine()
            inputType = if (password) InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD else InputType.TYPE_CLASS_TEXT
        }
        addView(e, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        return e
    }

    private fun save(key: String, value: String) = prefs.edit().putString(key, value).apply()

    private fun showMessage(title: String, text: String) {
        AlertDialog.Builder(this).setTitle(title).setMessage(text).setPositiveButton("OK", null).show()
    }

    // ------------------------------------------------------------------------------------------------ home

    private fun showHome() {
        val installed = NativeBridge.installedReleases(rootDir)
        if (installed == 0) { showSetup(); return }
        screen {
            title("Crash Bandicoot 2 Online")
            label("Vulkan 1.1 build for Android", 13f, DIM)
            if (installed == 3) {
                label("Release")
                val saved = prefs.getString("region", "") ?: ""
                val row = LinearLayout(context)
                row.orientation = LinearLayout.HORIZONTAL
                for ((text, value) in listOf("Automatic" to "", "American (NTSC-U)" to "ntsc", "European (PAL)" to "pal")) {
                    val b = Button(context).apply {
                        this.text = text; isAllCaps = false; setTextColor(Color.WHITE)
                        setBackgroundColor(if (saved == value) ORANGE_DARK else BUTTON)
                        setOnClickListener { save("region", value); showHome() }
                    }
                    row.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                addView(row)
            } else {
                label(if (installed == 1) "Installed: American release (NTSC-U)" else "Installed: European release (PAL)", 14f, DIM)
            }
            button("Play (offline)") { launchGame(online = false) }
            button("Play online") { showOnline() }
            button("Settings") { showSettings() }
            button(if (installed == 3) "Import a game disc again" else "Import another release") { showSetup() }
            label("This app does not contain the game. It runs your own copy of Crash Bandicoot 2.", 12f, DIM)
        }
    }

    // ------------------------------------------------------------------------------------------------ settings

    private fun showSettings() {
        screen {
            title("Settings")
            label("Resolution (internal rendering, 1x = the console's own picture)")
            val scales = listOf(1, 2, 3, 4)
            val row = LinearLayout(context)
            val cur = prefs.getInt("scale", 2)
            for (s in scales) {
                val b = Button(context).apply {
                    text = "${s}x"; isAllCaps = false; setTextColor(Color.WHITE)
                    setBackgroundColor(if (cur == s) ORANGE_DARK else BUTTON)
                    setOnClickListener { prefs.edit().putInt("scale", s).apply(); showSettings() }
                }
                row.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            }
            addView(row)
            label("2x is a good start. 3x and 4x need a fast phone.", 12f, DIM)
            val touch = CheckBox(context).apply {
                text = "On-screen controls"; setTextColor(FG); isChecked = prefs.getBoolean("touch", true)
                setOnCheckedChangeListener { _, on -> prefs.edit().putBoolean("touch", on).apply() }
            }
            addView(touch)
            label("Control opacity")
            addView(SeekBar(context).apply {
                max = 90; progress = (prefs.getFloat("opacity", 0.45f) * 100).toInt() - 10
                setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                    override fun onProgressChanged(s: SeekBar?, p: Int, u: Boolean) { prefs.edit().putFloat("opacity", (p + 10) / 100f).apply() }
                    override fun onStartTrackingTouch(s: SeekBar?) {}
                    override fun onStopTrackingTouch(s: SeekBar?) {}
                })
            })
            label("Control size")
            addView(SeekBar(context).apply {
                max = 100; progress = ((prefs.getFloat("size", 1.0f) - 0.6f) * 100).toInt()
                setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                    override fun onProgressChanged(s: SeekBar?, p: Int, u: Boolean) { prefs.edit().putFloat("size", 0.6f + p / 100f).apply() }
                    override fun onStartTrackingTouch(s: SeekBar?) {}
                    override fun onStopTrackingTouch(s: SeekBar?) {}
                })
            })
            label("More options (sound, filter, widescreen, controls binding) are in the game's own menu: tap MENU while playing.", 12f, DIM)
            button("Back") { showHome() }
        }
    }

    // ------------------------------------------------------------------------------------------------ setup / import

    private var importStatus: TextView? = null
    private var importBar: ProgressBar? = null

    private fun showSetup() {
        screen {
            title("Add the game")
            label("The game files are not part of this app. Pick your own Crash Bandicoot 2 disc image (a .bin, .iso or .img file; for a .cue/.bin pair pick the .bin), or a folder you already extracted from the disc.")
            label("Release on the disc:")
            val row = LinearLayout(context)
            for ((text, v) in listOf("Detect" to 0, "American" to 1, "European" to 2)) {
                val b = Button(context).apply {
                    this.text = text; isAllCaps = false; setTextColor(Color.WHITE)
                    setBackgroundColor(if (importWanted == v) ORANGE_DARK else BUTTON)
                    setOnClickListener { importWanted = v; showSetup() }
                }
                row.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            }
            addView(row)
            button("Choose disc image") {
                val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "*/*" }
                @Suppress("DEPRECATION") startActivityForResult(i, reqDisc)
            }
            button("Choose extracted game folder") {
                @Suppress("DEPRECATION") startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), reqFolder)
            }
            importBar = ProgressBar(context, null, android.R.attr.progressBarStyleHorizontal).apply { max = 1000; visibility = View.GONE }
            addView(importBar)
            importStatus = label("", 14f, ORANGE)
            if (NativeBridge.installedReleases(rootDir) != 0) button("Back") { showHome() }
        }
    }

    @Deprecated("kept simple: no extra libraries for the file pickers")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        val uri = data?.data
        if (resultCode != RESULT_OK || uri == null) return
        if (requestCode == reqDisc) importDiscUri(uri) else if (requestCode == reqFolder) importFolderUri(uri)
    }

    private fun setImportBusy(text: String, fraction: Float) {
        runOnUiThread {
            importStatus?.text = text
            importBar?.let { it.visibility = View.VISIBLE; it.progress = (fraction * 1000).toInt() }
        }
    }

    private fun displayName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) return it.getString(0) ?: "" }
        return uri.lastPathSegment ?: ""
    }

    private fun importDiscUri(uri: Uri) {
        val name = displayName(uri)
        if (name.lowercase().endsWith(".cue")) { showMessage("Pick the .bin file", "A .cue file only describes the disc. Pick the .bin (or .iso / .img) file next to it."); return }
        val pfd: ParcelFileDescriptor = try { contentResolver.openFileDescriptor(uri, "r") ?: return } catch (e: Exception) { showMessage("Cannot open the file", e.message ?: ""); return }
        val fd = pfd.detachFd()   // the native importer reads it as /proc/self/fd/N (it needs to seek, so the file must be on the phone)
        setImportBusy("Reading $name ...", 0f)
        thread {
            val err = NativeBridge.importDisc("/proc/self/fd/$fd", rootDir, importWanted, NativeBridge.Progress { done, total ->
                setImportBusy("Copying the game files ... ${done shr 20} of ${total shr 20} MB", if (total > 0) done.toFloat() / total else 0f)
            })
            try { ParcelFileDescriptor.adoptFd(fd).close() } catch (_: Exception) {}
            runOnUiThread {
                if (err.isEmpty()) showHome() else { importStatus?.text = ""; importBar?.visibility = View.GONE; showMessage("Import failed", err) }
            }
        }
    }

    private fun importFolderUri(uri: Uri) {
        val tree = DocumentFile.fromTreeUri(this, uri) ?: return
        setImportBusy("Looking at the folder ...", 0f)
        thread {
            val err = copyGameFolder(tree)
            runOnUiThread {
                if (err.isEmpty()) showHome() else { importStatus?.text = ""; importBar?.visibility = View.GONE; showMessage("Import failed", err) }
            }
        }
    }

    /** Copies SYSTEM.CNF, the executable and S0..S3 out of a folder the user picked. File names are made upper case: the game looks for them that way. */
    private fun copyGameFolder(tree: DocumentFile): String {
        val top = tree.listFiles()
        val names = top.mapNotNull { it.name?.uppercase() }
        val pal = names.contains("SCES_009.67")
        val ntsc = names.contains("SCUS_941.54")
        if (!pal && !ntsc) return "This folder has no SCUS_941.54 (American) or SCES_009.67 (European). Pick the folder with the files of the disc."
        if (importWanted == 1 && !ntsc) return "This folder is the European release, not the American one."
        if (importWanted == 2 && !pal) return "This folder is the American release, not the European one."
        val usePal = if (importWanted == 2) true else if (importWanted == 1) false else !ntsc
        val dest = File(filesDir, if (usePal) "data-pal" else "data")
        dest.deleteRecursively()
        dest.mkdirs()
        val wanted = setOf("SYSTEM.CNF", if (usePal) "SCES_009.67" else "SCUS_941.54", "S0", "S1", "S2", "S3")
        val jobs = ArrayList<Pair<DocumentFile, File>>()
        var total = 0L
        fun collect(dir: DocumentFile, out: File, top: Boolean) {
            for (f in dir.listFiles()) {
                val n = (f.name ?: continue).uppercase()
                if (top && n !in wanted) continue
                if (f.isDirectory) { val sub = File(out, n); sub.mkdirs(); collect(f, sub, false) }
                else { jobs.add(f to File(out, n)); total += f.length() }
            }
        }
        collect(tree, dest, true)
        if (jobs.isEmpty()) return "Nothing to copy was found in this folder."
        var done = 0L
        val buf = ByteArray(1 shl 20)
        for ((src, out) in jobs) {
            try {
                contentResolver.openInputStream(src.uri)?.use { input ->
                    FileOutputStream(out).use { o ->
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            o.write(buf, 0, n)
                            done += n
                            setImportBusy("Copying ${out.name} ... ${done shr 20} of ${total shr 20} MB", if (total > 0) done.toFloat() / total else 0f)
                        }
                    }
                }
            } catch (e: Exception) { dest.deleteRecursively(); return "Cannot copy ${out.name}: ${e.message}" }
        }
        return ""
    }

    // ------------------------------------------------------------------------------------------------ online lobby

    private fun showOnline() {
        screen {
            title("Play online")
            label("Players who type the same room name meet. Without a server address only players on this Wi-Fi find each other.", 13f, DIM)
            val name = field("Your name", "name", "")
            val room = field("Room", "room", "PUBLIC")
            val pass = field("Room password (empty = open)", "password", "", password = true)
            val rendezvous = field("Rendezvous server host:port (optional)", "rendezvous", "")
            val directory = field("Lobby directory URL (optional)", "directory", "")
            val joinInfo = label("", 12f, DIM)
            // the room list: rooms heard on this network, from the server and from the directory
            label("Rooms", 15f, ORANGE)
            val list = LinearLayout(context)
            list.orientation = LinearLayout.VERTICAL
            addView(list)
            roomsList = list
            var chosenEndpoints = ""
            var chosenRendezvous = ""
            var chosen = false
            fun persist() { save("name", name.text.toString()); save("room", room.text.toString()); save("password", pass.text.toString()); save("rendezvous", rendezvous.text.toString()); save("directory", directory.text.toString()) }
            button("Refresh the list with these server settings") { persist(); stopBrowsing(); startBrowsing(rendezvous.text.toString(), directory.text.toString()) }
            button("Join / create this room") {
                persist()
                val n = name.text.toString().trim()
                if (n.isEmpty()) { showMessage("Your name", "Type the name the other players see."); return@button }
                val rv = if (chosen && chosenRendezvous.isNotEmpty()) chosenRendezvous else rendezvous.text.toString().trim()
                val useDir = chosen && chosenRendezvous.isEmpty() && chosenEndpoints.isNotEmpty()
                launchGame(online = true, room = room.text.toString().trim().ifEmpty { "PUBLIC" }, password = pass.text.toString(), rendezvous = rv,
                    directory = directory.text.toString().trim(), seeds = if (useDir) chosenEndpoints else "", joinViaDirectory = useDir)
            }
            button("Back") { showHome() }
            // tapping a listed room fills the room name and remembers how to reach it
            roomsList?.tag = { r: List<String> ->
                room.setText(r[0]); chosen = true; chosenEndpoints = r.getOrElse(3) { "" }; chosenRendezvous = r.getOrElse(4) { "" }
                joinInfo.text = "Selected: ${r[0]}" + if (r.getOrElse(2) { "0" } == "1") " (password needed)" else ""
            }
            startBrowsing(rendezvous.text.toString(), directory.text.toString())
        }
    }

    private val refreshRooms = object : Runnable {
        override fun run() {
            val list = roomsList ?: return
            if (!browsing) return
            thread {
                val rows = try { NativeBridge.browseRooms().toList() } catch (e: Throwable) { emptyList() }
                runOnUiThread {
                    if (roomsList !== list) return@runOnUiThread
                    list.removeAllViews()
                    if (rows.isEmpty()) list.addView(TextView(this@MainActivity).apply { text = "No rooms yet."; setTextColor(DIM) })
                    @Suppress("UNCHECKED_CAST") val pick = list.tag as? (List<String>) -> Unit
                    for (r in rows) {
                        val f = r.split("\t")
                        val b = Button(this@MainActivity).apply {
                            text = "${f[0]}   (${f.getOrElse(1) { "0" }} players)" + if (f.getOrElse(2) { "0" } == "1") "   [password]" else ""
                            isAllCaps = false; setTextColor(Color.WHITE); setBackgroundColor(BUTTON_ALT)
                            setOnClickListener { pick?.invoke(f) }
                        }
                        list.addView(b)
                    }
                }
            }
            ui.postDelayed(this, 1500)
        }
    }

    private fun startBrowsing(rendezvous: String = prefs.getString("rendezvous", "") ?: "", directory: String = prefs.getString("directory", "") ?: "") {
        if (browsing) return
        browsing = true
        NativeBridge.browseStart(rendezvous.trim(), directory.trim())
        ui.post(refreshRooms)
    }

    private fun stopBrowsing() {
        if (!browsing) return
        browsing = false
        ui.removeCallbacks(refreshRooms)
        NativeBridge.browseStop()
    }

    // ------------------------------------------------------------------------------------------------ the game

    private fun launchGame(online: Boolean, room: String = "PUBLIC", password: String = "", rendezvous: String = "", directory: String = "",
                           seeds: String = "", joinViaDirectory: Boolean = false) {
        if (NativeBridge.isRunning()) return
        val dirForBrowse = directory
        // the native game keeps using the directory client's server list when the server is chosen automatically, so stop browsing only after starting
        val ok = NativeBridge.startGame(
            rootDir, prefs.getString("region", "") ?: "", prefs.getInt("scale", 2), online, prefs.getString("name", "") ?: "", room, password,
            rendezvous, dirForBrowse, seeds, joinViaDirectory, prefs.getFloat("opacity", 0.45f), prefs.getFloat("size", 1.0f), prefs.getBoolean("touch", true))
        if (!ok) { showMessage("Cannot start", "The game is already running."); return }
        stopBrowsing()
        val sv = SurfaceView(this)
        sv.holder.addCallback(this)
        surfaceView = sv
        content.removeAllViews()
        content.setBackgroundColor(Color.BLACK)
        content.addView(sv, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        inGame = true
        keepScreenOn(true)
        sv.requestFocus()
    }

    private fun keepScreenOn(on: Boolean) {
        if (on) window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        else window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    override fun onExit(code: Int, message: String) {
        runOnUiThread {
            inGame = false
            keepScreenOn(false)
            surfaceView?.holder?.removeCallback(this)
            surfaceView = null
            content.setBackgroundColor(BG)
            showHome()
            if (code == NativeBridge.EXIT_ERROR && message.isNotEmpty()) showMessage("The game stopped", message)
        }
    }

    override fun surfaceCreated(holder: SurfaceHolder) { NativeBridge.setSurface(holder.surface) }
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) { NativeBridge.setSurface(holder.surface) }
    override fun surfaceDestroyed(holder: SurfaceHolder) { NativeBridge.setSurface(null) }   // returns when the game has let go of the window

    // ------------------------------------------------------------------------------------------------ input

    override fun onTouchEvent(event: MotionEvent): Boolean = if (inGame) { sendTouches(event); true } else super.onTouchEvent(event)

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (inGame) { sendTouches(ev); return true }
        return super.dispatchTouchEvent(ev)
    }

    private fun sendTouches(ev: MotionEvent) {
        val up = ev.actionMasked == MotionEvent.ACTION_UP || ev.actionMasked == MotionEvent.ACTION_CANCEL
        val skip = if (ev.actionMasked == MotionEvent.ACTION_POINTER_UP) ev.actionIndex else -1
        val ids = IntArray(ev.pointerCount)
        val xs = FloatArray(ev.pointerCount)
        val ys = FloatArray(ev.pointerCount)
        var n = 0
        if (!up) for (i in 0 until ev.pointerCount) {
            if (i == skip) continue
            ids[n] = ev.getPointerId(i); xs[n] = ev.getX(i); ys[n] = ev.getY(i); n++
        }
        NativeBridge.touch(ids, xs, ys, n)
    }

    private fun isPad(e: KeyEvent): Boolean = (e.source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (e.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (!inGame) return super.dispatchKeyEvent(event)
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.keyCode == KeyEvent.KEYCODE_BACK) { if (down && event.repeatCount == 0) NativeBridge.back(); return true }
        if (isPad(event)) {
            if (event.repeatCount > 0) return true
            val b = KeyMap.padButton(event.keyCode)
            if (b >= 0) { padButtons[b] = down; padConnected = true; sendPad(); return true }
            if (event.keyCode == KeyEvent.KEYCODE_BUTTON_L2) { padAxes[4] = if (down) 1f else 0f; padConnected = true; sendPad(); return true }
            if (event.keyCode == KeyEvent.KEYCODE_BUTTON_R2) { padAxes[5] = if (down) 1f else 0f; padConnected = true; sendPad(); return true }
        }
        val k = KeyMap.glfwKey(event.keyCode)
        if (k >= 0) { NativeBridge.key(k, if (down) (if (event.repeatCount > 0) 2 else 1) else 0); return true }
        return super.dispatchKeyEvent(event)
    }

    override fun onGenericMotionEvent(e: MotionEvent): Boolean {
        if (!inGame || (e.source and InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(e)
        padAxes[0] = e.getAxisValue(MotionEvent.AXIS_X)
        padAxes[1] = e.getAxisValue(MotionEvent.AXIS_Y)
        padAxes[2] = e.getAxisValue(MotionEvent.AXIS_Z)
        padAxes[3] = e.getAxisValue(MotionEvent.AXIS_RZ)
        val lt = maxOf(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE))
        val rt = maxOf(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS))
        if (lt > 0.01f || padAxes[4] < 1f) padAxes[4] = lt
        if (rt > 0.01f || padAxes[5] < 1f) padAxes[5] = rt
        val hx = e.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y)
        padButtons[14] = hx < -0.5f; padButtons[12] = hx > 0.5f; padButtons[11] = hy < -0.5f; padButtons[13] = hy > 0.5f
        padConnected = true
        sendPad()
        return true
    }

    private fun sendPad() = NativeBridge.gamepad(padButtons, padAxes, padConnected)

    companion object {
        private val BG = Color.rgb(22, 32, 40)
        private val FG = Color.rgb(235, 235, 235)
        private val DIM = Color.rgb(150, 160, 170)
        private val ORANGE = Color.rgb(255, 170, 50)
        private val ORANGE_DARK = Color.rgb(176, 104, 24)
        private val BUTTON = Color.rgb(52, 72, 88)
        private val BUTTON_ALT = Color.rgb(40, 56, 70)
    }
}
