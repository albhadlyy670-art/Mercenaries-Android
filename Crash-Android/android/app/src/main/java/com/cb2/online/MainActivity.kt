package com.cb2.online

import android.Manifest
import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.provider.Settings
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
import java.io.File
import java.util.Locale
import kotlin.concurrent.thread

/**
 * One activity: the home screen, the disc import, the online lobby and the game itself (a SurfaceView the native Vulkan
 * renderer draws into). The game runs on a native thread; this class only forwards the surface and the input.
 */
class MainActivity : Activity(), SurfaceHolder.Callback, NativeBridge.ExitListener {
    private val ui = Handler(Looper.getMainLooper())
    private val prefs by lazy { getSharedPreferences("cb2", MODE_PRIVATE) }
    private val importer by lazy { GameImporter(this) }
    private lateinit var content: FrameLayout
    private var surfaceView: SurfaceView? = null
    private var inGame = false
    private var importing = false
    private var inBrowser = false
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
    private val reqGetContent = 103
    private val reqStorage = 104
    private val reqStoragePerm = 105

    // ------------------------------------------------------------------------------------------------ life cycle

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        NativeBridge.init(assets)
        NativeBridge.exitListener = this
        content = FrameLayout(this)
        content.setBackgroundColor(BG)
        setContentView(content)
        hideSystemBars()
        thread { importer.cleanupTemp() }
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
        inBrowser = false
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
        if (installed == 0) { showSetup(resetRegion = true); return }
        screen {
            title("Crash Bandicoot 2 Online")
            label("Vulkan 1.1 build for Android", 13f, DIM)
            val saved = prefs.getString("region", "") ?: ""
            val activePal = if (installed == 3) saved != "ntsc" else installed == 2
            if (installed == 3) {
                label("Release to play")
                val row = LinearLayout(context)
                row.orientation = LinearLayout.HORIZONTAL
                for ((text, value) in listOf("Automatic (PAL)" to "", "American (USA)" to "ntsc", "European (PAL)" to "pal")) {
                    val b = Button(context).apply {
                        this.text = text; isAllCaps = false; setTextColor(Color.WHITE)
                        setBackgroundColor(if (saved == value) ORANGE_DARK else BUTTON)
                        setOnClickListener { save("region", value); showHome() }
                    }
                    row.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                addView(row)
            } else {
                label(if (installed == 1) "Installed: American (USA / NTSC-U)" else "Installed: European (PAL)", 14f, DIM)
            }
            val activeLabel = if (activePal) "European (PAL)" else "American (USA)"
            button("Play offline — $activeLabel") { launchGame(online = false) }
            button("Play online — $activeLabel") { showOnline() }
            button("Settings") { showSettings() }
            button(if (installed == 3) "Manage / import game files" else "Import another release") { showSetup(resetRegion = true) }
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
            label("Picture")
            val fillRow = LinearLayout(context)
            val fillNow = prefs.getInt("fill", 0)
            for ((text, v) in listOf("Original 4:3" to 0, "Stretch (full screen)" to 1, "Zoom (crops top/bottom)" to 2)) {
                val b = Button(context).apply {
                    this.text = text; isAllCaps = false; setTextColor(Color.WHITE)
                    setBackgroundColor(if (fillNow == v) ORANGE_DARK else BUTTON)
                    setOnClickListener { prefs.edit().putInt("fill", v).apply(); showSettings() }
                }
                fillRow.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            }
            addView(fillRow)
            label("Stretch fills the whole screen but widens the picture. Zoom keeps the proportions and cuts off the top and bottom. Neither changes the game itself, so there are no graphics glitches (unlike the Widescreen option).", 12f, DIM)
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
    private val importControls = ArrayList<View>()

    private fun showSetup(resetRegion: Boolean = false) {
        if (resetRegion && !importing) importWanted = 0
        importControls.clear()
        val installed = NativeBridge.installedReleases(rootDir)
        val extDir = getExternalFilesDir(null)
        if (extDir != null && !extDir.exists()) extDir.mkdirs()
        screen {
            title("Add the game")
            label(
                "Pick a Crash Bandicoot 2 disc image (.bin, .iso, .img, .mdf or .zip), a game folder " +
                    "(extracted SCUS_941.54 / SCES_009.67 or a folder with .bin + .cue), or browse phone storage directly.",
                13f, FG
            )
            label("Release filter (leave on Detect unless a folder holds both):", 13f, DIM)
            val row = LinearLayout(context)
            for ((text, v) in listOf("Detect" to 0, "American (USA)" to 1, "European (PAL)" to 2)) {
                val b = Button(context).apply {
                    this.text = text; isAllCaps = false; setTextColor(Color.WHITE)
                    setBackgroundColor(if (importWanted == v) ORANGE_DARK else BUTTON)
                    isEnabled = !importing
                    setOnClickListener { if (!importing) { importWanted = v; showSetup(resetRegion = false) } }
                }
                importControls.add(b)
                row.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            }
            addView(row)

            importControls.add(button("Choose disc image (.bin, .iso, .img, .mdf, .zip)") {
                if (importing) return@button
                val openDoc = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                    addCategory(Intent.CATEGORY_OPENABLE)
                    type = "*/*"
                }
                try {
                    @Suppress("DEPRECATION") startActivityForResult(openDoc, reqDisc)
                } catch (_: ActivityNotFoundException) {
                    val getContent = Intent(Intent.ACTION_GET_CONTENT).apply {
                        addCategory(Intent.CATEGORY_OPENABLE)
                        type = "*/*"
                    }
                    try {
                        @Suppress("DEPRECATION") startActivityForResult(Intent.createChooser(getContent, "Choose disc image"), reqGetContent)
                    } catch (_: ActivityNotFoundException) {
                        showMessage("No file picker", "This phone has no system file picker. Use \"Browse phone storage (direct)\" or \"Scan app folder\" instead.")
                    }
                }
            }.apply { isEnabled = !importing })

            importControls.add(button("Choose game folder (extracted or .bin + .cue)") {
                if (importing) return@button
                try {
                    @Suppress("DEPRECATION") startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), reqFolder)
                } catch (_: ActivityNotFoundException) {
                    showMessage("No folder picker", "This phone has no system folder picker. Use \"Browse phone storage (direct)\" instead.")
                }
            }.apply { isEnabled = !importing })

            importControls.add(button("Browse phone storage (direct)") {
                if (importing) return@button
                if (hasStorageAccess()) showStorageBrowser(defaultBrowseDir()) else requestStorageAccess()
            }.apply { isEnabled = !importing })

            if (extDir != null) {
                importControls.add(button("Scan app folder (no permission needed)") {
                    if (importing) return@button
                    runImport { status -> importer.importLocalFolder(extDir, importWanted, status) }
                }.apply { isEnabled = !importing })
                label("App folder: ${extDir.absolutePath}", 11f, DIM)
            }

            val bar = ProgressBar(context, null, android.R.attr.progressBarStyleHorizontal).apply {
                max = 1000
                visibility = if (importing) View.VISIBLE else View.GONE
                isIndeterminate = true
            }
            importBar = bar
            addView(bar)
            importStatus = label(if (importing) "Importing ..." else "", 14f, ORANGE)

            if (installed != 0) {
                val manageRow = LinearLayout(context)
                manageRow.orientation = LinearLayout.HORIZONTAL
                if ((installed and 1) != 0) {
                    val b = Button(context).apply {
                        text = "Remove USA"; isAllCaps = false; setTextColor(Color.WHITE); setBackgroundColor(BUTTON_ALT)
                        isEnabled = !importing
                        setOnClickListener { if (!importing) confirmRemove(false) }
                    }
                    importControls.add(b)
                    manageRow.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                if ((installed and 2) != 0) {
                    val b = Button(context).apply {
                        text = "Remove Europe"; isAllCaps = false; setTextColor(Color.WHITE); setBackgroundColor(BUTTON_ALT)
                        isEnabled = !importing
                        setOnClickListener { if (!importing) confirmRemove(true) }
                    }
                    importControls.add(b)
                    manageRow.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                addView(manageRow)
                importControls.add(button("Back") { if (!importing) showHome() }.apply { isEnabled = !importing })
            }
        }
    }

    private fun confirmRemove(isPal: Boolean) {
        val label = if (isPal) "European (PAL)" else "American (USA / NTSC-U)"
        AlertDialog.Builder(this)
            .setTitle("Remove $label?")
            .setMessage("This deletes the imported $label game files from this app. Your memory card saves are kept.")
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Remove") { _, _ ->
                File(filesDir, if (isPal) "data-pal" else "data").deleteRecursively()
                val cur = prefs.getString("region", "") ?: ""
                if ((isPal && cur == "pal") || (!isPal && cur == "ntsc")) save("region", "")
                showSetup(resetRegion = false)
            }
            .show()
    }

    private fun hasStorageAccess(): Boolean =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) Environment.isExternalStorageManager()
        else checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    private fun requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            AlertDialog.Builder(this)
                .setTitle("Allow storage access")
                .setMessage("To browse folders like Download directly (bypassing Android's file picker), allow \"All files access\" on the next screen, then return here.")
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Open settings") { _, _ ->
                    try {
                        @Suppress("DEPRECATION") startActivityForResult(
                            Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:$packageName")),
                            reqStorage
                        )
                    } catch (_: ActivityNotFoundException) {
                        try {
                            @Suppress("DEPRECATION") startActivityForResult(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION), reqStorage)
                        } catch (_: ActivityNotFoundException) {
                            showMessage("Cannot open settings", "Grant storage access in system Settings -> Apps -> Crash Bandicoot 2 Online, or use \"Scan app folder\".")
                        }
                    }
                }
                .show()
        } else {
            requestPermissions(arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE), reqStoragePerm)
        }
    }

    private fun defaultBrowseDir(): File {
        val dl = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
        if (dl != null && dl.isDirectory && dl.canRead()) return dl
        return Environment.getExternalStorageDirectory() ?: filesDir
    }

    private fun showStorageBrowser(dir: File) {
        val current = if (dir.isDirectory) dir else defaultBrowseDir()
        screen {
            inBrowser = true
            title("Browse storage")
            label(current.absolutePath, 12f, DIM)
            val nav = LinearLayout(context)
            nav.orientation = LinearLayout.HORIZONTAL
            val parent = current.parentFile
            fun navBtn(text: String, bg: Int = BUTTON, enabled: Boolean = true, onClick: () -> Unit) {
                val b = Button(context).apply {
                    this.text = text; isAllCaps = false; setTextColor(Color.WHITE); setBackgroundColor(bg); isEnabled = enabled
                    setOnClickListener { if (!importing) onClick() }
                }
                nav.addView(b, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            }
            navBtn(".. Up", enabled = parent != null) { if (parent != null) showStorageBrowser(parent) }
            navBtn("Download") {
                val dl = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
                if (dl != null) showStorageBrowser(dl)
            }
            navBtn("Storage") {
                Environment.getExternalStorageDirectory()?.let { showStorageBrowser(it) }
            }
            navBtn("Back") { showSetup(resetRegion = false) }
            addView(nav)

            button("Import this folder (${current.name.ifEmpty { "/" }})") {
                if (importing) return@button
                showSetup(resetRegion = false)
                runImport { status -> importer.importLocalFolder(current, importWanted, status) }
            }.apply { setBackgroundColor(ORANGE_DARK) }

            val raw = try { current.listFiles() } catch (_: Exception) { null }
            if (raw == null) {
                label("Cannot read this folder (permission denied by Android).", 14f, ORANGE)
                return@screen
            }
            val dirs = raw.filter { it.isDirectory && !it.name.startsWith(".") }.sortedBy { it.name.lowercase(Locale.ROOT) }
            val files = raw.filter { it.isFile && GameImporter.isBrowsableFile(it.name) }.sortedBy { it.name.lowercase(Locale.ROOT) }
            val hasExe = raw.any {
                val n = GameImporter.normalizeIsoName(it.name)
                it.isFile && (n == "SCUS_941.54" || n == "SCES_009.67")
            }
            if (hasExe) {
                label("Extracted Crash Bandicoot 2 files detected here! Tap \"Import this folder\" above.", 13f, ORANGE)
            }
            if (dirs.isEmpty() && files.isEmpty()) {
                label("No subfolders or disc images (.bin, .cue, .iso, .img, .mdf, .zip) here.", 13f, DIM)
            }
            for (d in dirs) {
                val b = button("[Folder]  ${d.name}") { if (!importing) showStorageBrowser(d) }
                b.gravity = Gravity.START or Gravity.CENTER_VERTICAL
                b.setPadding(dp(12), dp(8), dp(12), dp(8))
                b.setBackgroundColor(BUTTON_ALT)
            }
            for (f in files) {
                val b = button("${f.name}   (${GameImporter.fmtMb(f.length())})") {
                    if (importing) return@button
                    showSetup(resetRegion = false)
                    runImport { status -> importer.importLocalFile(f, importWanted, status) }
                }
                b.gravity = Gravity.START or Gravity.CENTER_VERTICAL
                b.setPadding(dp(12), dp(8), dp(12), dp(8))
            }
        }
    }

    @Deprecated("kept simple: no extra libraries for the file pickers")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == reqStorage) {
            if (hasStorageAccess()) showStorageBrowser(defaultBrowseDir())
            else showMessage("Permission not granted", "Storage access was not enabled. You can still use \"Choose disc image\", \"Choose game folder\", or \"Scan app folder\".")
            return
        }
        val uri = data?.data
        if (resultCode != RESULT_OK || uri == null || importing) return
        when (requestCode) {
            reqDisc, reqGetContent -> runImport { status -> importer.importUri(uri, importWanted, status) }
            reqFolder -> runImport { status -> importer.importTreeUri(uri, importWanted, status) }
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == reqStoragePerm) {
            if (grantResults.firstOrNull() == PackageManager.PERMISSION_GRANTED) showStorageBrowser(defaultBrowseDir())
            else showMessage("Permission not granted", "Storage permission was denied. You can still use \"Choose disc image\", \"Choose game folder\", or \"Scan app folder\".")
        }
    }

    private fun runImport(work: (GameImporter.Status) -> GameImporter.Outcome) {
        if (importing) return
        if (importBar?.isAttachedToWindow != true) showSetup(resetRegion = false)
        importing = true
        keepScreenOn(true)
        for (v in importControls) v.isEnabled = false
        setImportBusy("Starting import ...", -1f)
        thread(name = "CB2Import") {
            val outcome = try {
                work { text, frac -> setImportBusy(text, frac) }
            } catch (t: Throwable) {
                GameImporter.Outcome.Err("Import failed: ${t.message ?: t.javaClass.simpleName}")
            }
            runOnUiThread {
                importing = false
                if (!inGame) keepScreenOn(false)
                if (isFinishing || isDestroyed) return@runOnUiThread
                when (outcome) {
                    is GameImporter.Outcome.Ok -> {
                        save("region", outcome.regionId)
                        showHome()
                        val rel = if (outcome.regionId == "pal") "European (PAL)" else "American (USA / NTSC-U)"
                        val detail = if (outcome.files > 0) " (${outcome.files} files, ${GameImporter.fmtMb(outcome.bytes)})" else ""
                        showMessage("Import complete", "Imported $rel release$detail.")
                    }
                    is GameImporter.Outcome.Err -> {
                        showSetup(resetRegion = false)
                        showMessage("Import failed", outcome.message)
                    }
                }
            }
        }
    }

    private fun setImportBusy(text: String, fraction: Float) {
        runOnUiThread {
            importStatus?.text = text
            importBar?.let {
                it.visibility = View.VISIBLE
                if (fraction < 0f) {
                    it.isIndeterminate = true
                } else {
                    it.isIndeterminate = false
                    it.progress = (fraction.coerceIn(0f, 1f) * 1000).toInt()
                }
            }
        }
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
            rendezvous, dirForBrowse, seeds, joinViaDirectory, prefs.getFloat("opacity", 0.45f), prefs.getFloat("size", 1.0f), prefs.getBoolean("touch", true), prefs.getInt("fill", 0))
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
        if (!inGame) {
            if (event.keyCode == KeyEvent.KEYCODE_BACK) {
                if (importing) return true
                if (inBrowser) {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) showSetup(resetRegion = false)
                    return true
                }
            }
            return super.dispatchKeyEvent(event)
        }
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
