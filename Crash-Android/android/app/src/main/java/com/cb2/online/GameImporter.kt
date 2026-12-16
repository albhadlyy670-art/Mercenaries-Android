package com.cb2.online

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.util.Log
import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.InputStream
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipInputStream

/**
 * Imports Crash Bandicoot 2 (NTSC-U SCUS_941.54 or PAL SCES_009.67) into the app's private storage
 * (`filesDir/data` or `filesDir/data-pal`).
 *
 * Unlike passing `/proc/self/fd/N` to C++ (which SELinux / FUSE / third-party SAF providers often reject),
 * disc images from Android's picker are read directly via POSIX `pread` on the open descriptor, and
 * automatically fall back to streaming through `ContentResolver.openInputStream` into a temporary file
 * when the provider supplies a non-seekable pipe or proxy descriptor.
 */
class GameImporter(private val context: Context) {

    sealed class Outcome {
        data class Ok(val regionId: String, val files: Int, val bytes: Long) : Outcome()
        data class Err(val message: String) : Outcome()
    }

    fun interface Status {
        fun onStatus(text: String, fraction: Float)
    }

    private val resolver get() = context.contentResolver
    private val filesDir get() = context.filesDir
    private val tmpRoot get() = File(filesDir, ".import_tmp")

    fun cleanupTemp() {
        tmpRoot.deleteRecursively()
        File(filesDir, "data.importing").deleteRecursively()
        File(filesDir, "data-pal.importing").deleteRecursively()
        File(filesDir, "data.old").deleteRecursively()
        File(filesDir, "data-pal.old").deleteRecursively()
    }

    // -------------------------------------------------------------------------------------------- public entry points

    /** Imports a single file picked via SAF (`ACTION_OPEN_DOCUMENT` / `ACTION_GET_CONTENT`). */
    fun importUri(uri: Uri, expect: Int, status: Status): Outcome {
        cleanupTemp()
        return try {
            importUriInner(uri, null, -1L, expect, status)
        } catch (t: Throwable) {
            Log.e(TAG, "importUri failed for $uri", t)
            Outcome.Err("Import failed: ${t.message ?: t.javaClass.simpleName}")
        } finally {
            tmpRoot.deleteRecursively()
        }
    }

    /** Imports a folder picked via SAF (`ACTION_OPEN_DOCUMENT_TREE`). */
    fun importTreeUri(treeUri: Uri, expect: Int, status: Status): Outcome {
        cleanupTemp()
        return try {
            status.onStatus("Scanning folder ...", -1f)
            val rootDocId = try {
                DocumentsContract.getTreeDocumentId(treeUri)
            } catch (e: Exception) {
                null
            }
            val candidates = ArrayList<SafFolder>()
            val topListing = ArrayList<String>()
            var activeTreeUri: Uri? = null
            if (rootDocId != null) {
                activeTreeUri = treeUri
                collectSafFolders(treeUri, rootDocId, 0, candidates, topListing)
            } else {
                val tree = DocumentFile.fromTreeUri(context, treeUri)
                    ?: return Outcome.Err("Could not open the selected folder. Try 'Browse phone storage' instead.")
                collectDocFileFolders(tree, 0, candidates, topListing)
            }
            importFromSafCandidates(activeTreeUri, candidates, topListing, expect, status)
        } catch (t: Throwable) {
            Log.e(TAG, "importTreeUri failed for $treeUri", t)
            Outcome.Err("Could not read the selected folder: ${t.message ?: t.javaClass.simpleName}. Try 'Browse phone storage' instead.")
        } finally {
            tmpRoot.deleteRecursively()
        }
    }

    /** Imports a single local file from direct storage. */
    fun importLocalFile(file: File, expect: Int, status: Status): Outcome {
        cleanupTemp()
        return try {
            importLocalFileInner(file, expect, status)
        } catch (t: Throwable) {
            Log.e(TAG, "importLocalFile failed for ${file.absolutePath}", t)
            Outcome.Err("Import failed: ${t.message ?: t.javaClass.simpleName}")
        } finally {
            tmpRoot.deleteRecursively()
        }
    }

    /** Imports a local directory (extracted files or disc image / .cue / .zip) from direct storage. */
    fun importLocalFolder(dir: File, expect: Int, status: Status): Outcome {
        cleanupTemp()
        return try {
            if (!dir.exists() || !dir.isDirectory) {
                return Outcome.Err("Folder does not exist: ${dir.absolutePath}")
            }
            status.onStatus("Scanning ${dir.name.ifEmpty { dir.absolutePath }} ...", -1f)
            val candidates = ArrayList<File>()
            val topListing = ArrayList<String>()
            collectLocalFolders(dir, 0, candidates, topListing)
            importFromLocalCandidates(dir, candidates, topListing, expect, status)
        } catch (t: Throwable) {
            Log.e(TAG, "importLocalFolder failed for ${dir.absolutePath}", t)
            Outcome.Err("Could not read folder: ${t.message ?: t.javaClass.simpleName}")
        } finally {
            tmpRoot.deleteRecursively()
        }
    }

    // -------------------------------------------------------------------------------------------- SAF single file

    private fun importUriInner(uri: Uri, knownName: String?, knownSize: Long, expect: Int, status: Status): Outcome {
        val name = knownName?.takeIf { it.isNotEmpty() } ?: displayName(uri).ifEmpty { "disc.bin" }
        val size = if (knownSize >= 0L) knownSize else fileSize(uri)
        status.onStatus("Opening $name ...", -1f)

        val head = peekUri(uri)
        val tag = detectFormatTag(head, name)
        when (tag) {
            "ZIP" -> return importZipFromUri(uri, name, size, expect, status)
            "CUE" -> return Outcome.Err(
                "\"$name\" is a .cue sheet, which only lists the tracks. Pick the matching .bin file instead, " +
                    "or use \"Choose game folder\" on the folder containing both, or use \"Browse phone storage\" (which opens .cue files directly)."
            )
            "7Z", "RAR", "GZ", "CHD", "ECM", "PBP", "MDS", "CCD", "SUB" -> return Outcome.Err(unsupportedMessage(tag, name))
        }

        // First try reading directly via the already-open file descriptor (no /proc/self/fd/N re-open).
        var fallbackReason: String? = null
        val pfd = try {
            resolver.openFileDescriptor(uri, "r")
        } catch (e: Exception) {
            Log.w(TAG, "openFileDescriptor failed for $name: ${e.message}")
            fallbackReason = e.message ?: "openFileDescriptor failed"
            null
        }
        if (pfd != null) {
            try {
                pfd.use { d ->
                    val raw = NativeBridge.importDiscFd(
                        d.fd, filesDir.absolutePath, expect, name,
                        makeNativeProgress("Extracting game files", status)
                    )
                    when (val parsed = parseNative(raw)) {
                        is NativeRes.Done -> return parsed.outcome
                        is NativeRes.Fallback -> fallbackReason = parsed.reason
                    }
                }
            } catch (e: Exception) {
                Log.w(TAG, "importDiscFd threw for $name: ${e.message}")
                fallbackReason = e.message ?: "descriptor read failed"
            }
        } else if (fallbackReason == null) {
            fallbackReason = "provider returned no file descriptor"
        }

        // Fallback: stream through InputStream into a temporary file inside app-private storage, then extract.
        Log.i(TAG, "Using copy fallback for $name ($fallbackReason)")
        if (size > 0L) {
            ensureSpace(size)?.let { return Outcome.Err(it) }
        }
        tmpRoot.mkdirs()
        val tmpFile = File(tmpRoot, "disc_copy.bin")
        try {
            val input = try {
                resolver.openInputStream(uri)
            } catch (e: Exception) {
                null
            } ?: return Outcome.Err("Cannot open \"$name\" ($fallbackReason). Try \"Browse phone storage\" or copy it to the app folder.")

            val copied = input.use { src ->
                copyStreamToFile(src, tmpFile, size, "Copying $name", status)
            }
            if (copied <= 0L) {
                return Outcome.Err("Could not read any data from \"$name\".")
            }
            val tmpHead = peekFile(tmpFile)
            val tmpTag = detectFormatTag(tmpHead, name)
            when (tmpTag) {
                "ZIP" -> return importZipLocalFile(tmpFile, name, expect, status)
                "CUE" -> return Outcome.Err("\"$name\" is a .cue sheet. Pick the matching .bin file instead.")
                "7Z", "RAR", "GZ", "CHD", "ECM", "PBP", "MDS", "CCD", "SUB" -> return Outcome.Err(unsupportedMessage(tmpTag, name))
            }
            return importLocalRawDisc(tmpFile, name, expect, status)
        } finally {
            tmpFile.delete()
        }
    }

    // -------------------------------------------------------------------------------------------- local single file

    private fun importLocalFileInner(file: File, expect: Int, status: Status): Outcome {
        if (!file.exists()) return Outcome.Err("File not found: ${file.name}")
        if (!file.isFile) return Outcome.Err("Not a file: ${file.name}")
        if (!file.canRead()) return Outcome.Err("Cannot read \"${file.name}\" (permission denied).")

        val name = file.name
        val head = peekFile(file)
        val tag = detectFormatTag(head, name)
        when (tag) {
            "CUE" -> {
                val cueText = try { file.readText() } catch (e: Exception) {
                    return Outcome.Err("Cannot read \"$name\": ${e.message}")
                }
                val binName = parseCueFileName(cueText)
                    ?: return Outcome.Err("\"$name\" does not name a disc image file.")
                val target = resolveSiblingFile(file.parentFile, binName)
                    ?: return Outcome.Err("\"$name\" points to \"$binName\", which was not found in the same folder.")
                return importLocalFileInner(target, expect, status)
            }
            "ZIP" -> return importZipLocalFile(file, name, expect, status)
            "7Z", "RAR", "GZ", "CHD", "ECM", "PBP", "MDS", "CCD", "SUB" -> return Outcome.Err(unsupportedMessage(tag, name))
        }
        return importLocalRawDisc(file, name, expect, status)
    }

    private fun importLocalRawDisc(file: File, displayName: String, expect: Int, status: Status): Outcome {
        status.onStatus("Reading $displayName ...", -1f)
        val progress = makeNativeProgress("Extracting game files", status)
        // Prefer fd-based open so unusual characters in the host path never hit JNI Modified UTF-8 issues.
        val pfd = try {
            ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        } catch (e: Exception) {
            null
        }
        if (pfd != null) {
            pfd.use { d ->
                val raw = NativeBridge.importDiscFd(d.fd, filesDir.absolutePath, expect, displayName, progress)
                when (val parsed = parseNative(raw)) {
                    is NativeRes.Done -> return parsed.outcome
                    is NativeRes.Fallback -> Log.w(TAG, "local fd fallback for $displayName: ${parsed.reason}")
                }
            }
        }
        val raw = NativeBridge.importDisc(file.absolutePath, filesDir.absolutePath, expect, progress)
        return when (val parsed = parseNative(raw)) {
            is NativeRes.Done -> parsed.outcome
            is NativeRes.Fallback -> Outcome.Err(parsed.reason)
        }
    }

    // -------------------------------------------------------------------------------------------- ZIP support

    private data class ZipPlan(
        val extractedPrefix: String? = null,
        val extractedPal: Boolean = false,
        val extractedTotal: Long = 0L,
        val imageEntryName: String? = null,
        val imageEntrySize: Long = -1L,
        val error: String? = null
    )

    private data class ZipItemInfo(val rawName: String, val cleanPath: String, val isDir: Boolean, val size: Long)

    private fun importZipFromUri(uri: Uri, name: String, zipSize: Long, expect: Int, status: Status): Outcome {
        status.onStatus("Inspecting $name ...", -1f)
        val copiedZip = try {
            // Read directly via two-pass ZipInputStream when the provider allows reopening; otherwise fall back to copying.
            val scan = scanZipStream { resolver.openInputStream(uri) }
            if (scan != null) {
                val (items, cueBin) = scan
                val plan = buildZipPlan(items, cueBin, expect, name)
                if (plan.error != null) return Outcome.Err(plan.error)
                if (plan.extractedPrefix != null) {
                    if (plan.extractedTotal > 0L) ensureSpace(plan.extractedTotal)?.let { return Outcome.Err(it) }
                    val res = extractZipFilesFromStream({ resolver.openInputStream(uri) }, plan, status)
                    if (res != null) return res
                } else if (plan.imageEntryName != null) {
                    if (plan.imageEntrySize > 0L) ensureSpace(plan.imageEntrySize)?.let { return Outcome.Err(it) }
                    val res = extractZipImageFromStream({ resolver.openInputStream(uri) }, plan, expect, status)
                    if (res != null) return res
                }
            }
            // Fallback: copy the ZIP once to app temp storage and open with ZipFile.
            if (zipSize > 0L) ensureSpace(zipSize)?.let { return Outcome.Err(it) }
            tmpRoot.mkdirs()
            val f = File(tmpRoot, "archive.zip")
            val input = resolver.openInputStream(uri)
                ?: return Outcome.Err("Cannot open \"$name\".")
            input.use { copyStreamToFile(it, f, zipSize, "Copying $name", status) }
            f
        } catch (e: Exception) {
            return Outcome.Err("Could not read ZIP \"$name\": ${e.message}")
        }
        return try {
            importZipLocalFile(copiedZip, name, expect, status)
        } finally {
            copiedZip.delete()
        }
    }

    private fun importZipLocalFile(file: File, label: String, expect: Int, status: Status): Outcome {
        status.onStatus("Inspecting $label ...", -1f)
        return try {
            ZipFile(file).use { zf ->
                val items = ArrayList<ZipItemInfo>()
                val cueBins = ArrayList<String>()
                val entries = zf.entries()
                while (entries.hasMoreElements()) {
                    val e: ZipEntry = entries.nextElement()
                    val clean = sanitizeZipPath(e.name) ?: continue
                    items.add(ZipItemInfo(e.name, clean, e.isDirectory, e.size))
                    if (!e.isDirectory && clean.lowercase(Locale.ROOT).endsWith(".cue") && e.size in 1..65536) {
                        zf.getInputStream(e).use { inp ->
                            val text = inp.readBytes().toString(Charsets.UTF_8)
                            parseCueFileName(text)?.let { cueBins.add(it) }
                        }
                    }
                }
                val plan = buildZipPlan(items, cueBins.firstOrNull(), expect, label)
                if (plan.error != null) return Outcome.Err(plan.error)
                if (plan.extractedPrefix != null) {
                    val exeName = if (plan.extractedPal) PAL_EXE else NTSC_EXE
                    val staging = prepareStaging(plan.extractedPal)
                    var copied = 0L
                    var count = 0
                    val total = plan.extractedTotal.coerceAtLeast(1L)
                    val buf = ByteArray(COPY_BUF)
                    var lastReport = 0L
                    val wanted = setOf("SYSTEM.CNF", exeName)
                    try {
                        for (it in items) {
                            if (it.isDir) continue
                            val rel = mapExtractedZipRel(it.cleanPath, plan.extractedPrefix, wanted) ?: continue
                            val outFile = File(staging, rel)
                            outFile.parentFile?.mkdirs()
                            val ze = zf.getEntry(it.rawName) ?: continue
                            zf.getInputStream(ze).use { inp ->
                                FileOutputStream(outFile).use { out ->
                                    while (true) {
                                        val n = inp.read(buf)
                                        if (n <= 0) break
                                        out.write(buf, 0, n)
                                        copied += n
                                        if (copied - lastReport >= REPORT_STEP) {
                                            lastReport = copied
                                            status.onStatus("Extracting ${outFile.name} ... ${fmtMb(copied)}", if (plan.extractedTotal > 0) copied.toFloat() / total else -1f)
                                        }
                                    }
                                }
                            }
                            count++
                        }
                        finishExtractedStaging(staging, plan.extractedPal, count, copied)
                    } catch (e: Exception) {
                        staging.deleteRecursively()
                        Outcome.Err("Failed to extract from \"$label\": ${e.message}")
                    }
                } else {
                    val targetName = plan.imageEntryName ?: return Outcome.Err("No disc image found inside \"$label\".")
                    val ze = zf.getEntry(targetName) ?: return Outcome.Err("Could not read \"$targetName\" inside \"$label\".")
                    if (ze.size > 0L) ensureSpace(ze.size)?.let { return Outcome.Err(it) }
                    tmpRoot.mkdirs()
                    val tmpImg = File(tmpRoot, "from_zip.bin")
                    try {
                        val entryLabel = File(targetName).name
                        zf.getInputStream(ze).use { inp ->
                            copyStreamToFile(inp, tmpImg, ze.size, "Unpacking $entryLabel", status)
                        }
                        importLocalRawDisc(tmpImg, entryLabel, expect, status)
                    } finally {
                        tmpImg.delete()
                    }
                }
            }
        } catch (e: Exception) {
            Outcome.Err("Cannot open ZIP \"$label\": ${e.message}")
        }
    }

    private fun scanZipStream(open: () -> InputStream?): Pair<List<ZipItemInfo>, String?>? {
        val raw = try { open() } catch (e: Exception) { return null } ?: return null
        val items = ArrayList<ZipItemInfo>()
        var cueBin: String? = null
        return try {
            ZipInputStream(raw.buffered(COPY_BUF)).use { zis ->
                while (true) {
                    val e = zis.nextEntry ?: break
                    val clean = sanitizeZipPath(e.name)
                    if (clean != null) {
                        items.add(ZipItemInfo(e.name, clean, e.isDirectory, e.size))
                        if (cueBin == null && !e.isDirectory && clean.lowercase(Locale.ROOT).endsWith(".cue")) {
                            val data = readUpTo(zis, 65536)
                            cueBin = parseCueFileName(data.toString(Charsets.UTF_8))
                        }
                    }
                    zis.closeEntry()
                }
            }
            items to cueBin
        } catch (e: Exception) {
            Log.w(TAG, "scanZipStream failed: ${e.message}")
            null
        }
    }

    private fun extractZipFilesFromStream(open: () -> InputStream?, plan: ZipPlan, status: Status): Outcome? {
        val raw = try { open() } catch (e: Exception) { return null } ?: return null
        val prefix = plan.extractedPrefix ?: return null
        val exeName = if (plan.extractedPal) PAL_EXE else NTSC_EXE
        val wanted = setOf("SYSTEM.CNF", exeName)
        val staging = prepareStaging(plan.extractedPal)
        return try {
            var copied = 0L
            var count = 0
            var lastReport = 0L
            val buf = ByteArray(COPY_BUF)
            ZipInputStream(raw.buffered(COPY_BUF)).use { zis ->
                while (true) {
                    val e = zis.nextEntry ?: break
                    if (!e.isDirectory) {
                        val clean = sanitizeZipPath(e.name)
                        val rel = if (clean != null) mapExtractedZipRel(clean, prefix, wanted) else null
                        if (rel != null) {
                            val outFile = File(staging, rel)
                            outFile.parentFile?.mkdirs()
                            FileOutputStream(outFile).use { out ->
                                while (true) {
                                    val n = zis.read(buf)
                                    if (n <= 0) break
                                    out.write(buf, 0, n)
                                    copied += n
                                    if (copied - lastReport >= REPORT_STEP) {
                                        lastReport = copied
                                        status.onStatus(
                                            "Extracting ${outFile.name} ... ${fmtMb(copied)}",
                                            if (plan.extractedTotal > 0) copied.toFloat() / plan.extractedTotal else -1f
                                        )
                                    }
                                }
                            }
                            count++
                        }
                    }
                    zis.closeEntry()
                }
            }
            finishExtractedStaging(staging, plan.extractedPal, count, copied)
        } catch (e: Exception) {
            staging.deleteRecursively()
            Log.w(TAG, "extractZipFilesFromStream failed: ${e.message}")
            null
        }
    }

    private fun extractZipImageFromStream(open: () -> InputStream?, plan: ZipPlan, expect: Int, status: Status): Outcome? {
        val raw = try { open() } catch (e: Exception) { return null } ?: return null
        val target = plan.imageEntryName ?: return null
        tmpRoot.mkdirs()
        val tmpImg = File(tmpRoot, "from_zip.bin")
        return try {
            var found = false
            ZipInputStream(raw.buffered(COPY_BUF)).use { zis ->
                while (true) {
                    val e = zis.nextEntry ?: break
                    if (!e.isDirectory && e.name == target) {
                        found = true
                        val entryLabel = File(target.replace('\\', '/')).name
                        val knownSz = if (e.size > 0L) e.size else plan.imageEntrySize
                        if (knownSz > 0L) ensureSpace(knownSz)?.let { return Outcome.Err(it) }
                        copyStreamToFile(zis, tmpImg, knownSz, "Unpacking $entryLabel", status)
                        zis.closeEntry()
                        break
                    }
                    zis.closeEntry()
                }
            }
            if (!found) return null
            importLocalRawDisc(tmpImg, File(target.replace('\\', '/')).name, expect, status)
        } catch (e: Exception) {
            Log.w(TAG, "extractZipImageFromStream failed: ${e.message}")
            null
        } finally {
            tmpImg.delete()
        }
    }

    private fun buildZipPlan(items: List<ZipItemInfo>, cueBin: String?, expect: Int, label: String): ZipPlan {
        if (items.isEmpty()) return ZipPlan(error = "\"$label\" is empty or not a valid ZIP archive.")
        // 1. Look for extracted disc layout (SCUS_941.54 / SCES_009.67) at any folder prefix.
        data class FoundExe(val prefix: String, val isPal: Boolean, val depth: Int)
        val found = ArrayList<FoundExe>()
        for (it in items) {
            if (it.isDir) continue
            val slash = it.cleanPath.lastIndexOf('/')
            val prefix = if (slash >= 0) it.cleanPath.substring(0, slash + 1) else ""
            val base = normalizeIsoName(if (slash >= 0) it.cleanPath.substring(slash + 1) else it.cleanPath)
            val depth = if (prefix.isEmpty()) 0 else prefix.count { it == '/' }
            if (base == NTSC_EXE) found.add(FoundExe(prefix, false, depth))
            if (base == PAL_EXE) found.add(FoundExe(prefix, true, depth))
        }
        if (found.isNotEmpty()) {
            val picked = found.sortedBy { it.depth }.firstOrNull {
                expect == 0 || (expect == 1 && !it.isPal) || (expect == 2 && it.isPal)
            }
            if (picked == null) {
                val hasPal = found.any { it.isPal }
                return ZipPlan(error = wrongRegionMessage(hasPal, expect))
            }
            val exeName = if (picked.isPal) PAL_EXE else NTSC_EXE
            val wanted = setOf("SYSTEM.CNF", exeName)
            var total = 0L
            for (it in items) {
                if (!it.isDir && mapExtractedZipRel(it.cleanPath, picked.prefix, wanted) != null && it.size > 0L) {
                    total += it.size
                }
            }
            return ZipPlan(extractedPrefix = picked.prefix, extractedPal = picked.isPal, extractedTotal = total)
        }

        // 2. Look for a disc image (.bin / .iso / .img / .mdf) inside the ZIP.
        val images = items.filter { !it.isDir && isRawDiscExt(it.cleanPath) }
        if (images.isNotEmpty()) {
            val preferred = if (cueBin != null) {
                val want = cueBin.uppercase(Locale.ROOT)
                images.firstOrNull { File(it.cleanPath).name.uppercase(Locale.ROOT) == want }
            } else null
            val chosen = preferred ?: images.maxByOrNull { it.size } ?: images.first()
            return ZipPlan(imageEntryName = chosen.rawName, imageEntrySize = chosen.size)
        }

        // 3. Nothing usable: check for nested compressed formats or list what was found.
        val unsupported = items.firstOrNull { !it.isDir && isUnsupportedExt(it.cleanPath) }
        if (unsupported != null) {
            val fn = File(unsupported.cleanPath).name
            val tag = extToTag(fn)
            if (tag != null) return ZipPlan(error = "Inside \"$label\": ${unsupportedMessage(tag, fn)}")
        }
        val jp = items.any { !it.isDir && normalizeIsoName(File(it.cleanPath).name) == JP_EXE }
        if (jp) return ZipPlan(error = JP_MSG)
        val preview = items.filter { !it.isDir }.take(10).joinToString(", ") { it.cleanPath }
        return ZipPlan(error = "No Crash Bandicoot 2 disc image (.bin, .iso, .img, .mdf) or game files found inside \"$label\". Found: $preview")
    }

    private fun sanitizeZipPath(raw: String): String? {
        val parts = raw.replace('\\', '/').split('/').filter { it.isNotEmpty() && it != "." }
        if (parts.isEmpty() || parts.any { it == ".." }) return null
        return parts.joinToString("/")
    }

    private fun mapExtractedZipRel(cleanPath: String, prefix: String, wantedRoot: Set<String>): String? {
        if (!cleanPath.startsWith(prefix)) return null
        val rest = cleanPath.substring(prefix.length)
        val parts = rest.split('/')
        if (parts.size == 1) {
            val n = normalizeIsoName(parts[0])
            return if (n in wantedRoot) n else null
        }
        if (parts.size == 2) {
            val dir = parts[0].uppercase(Locale.ROOT)
            val file = normalizeIsoName(parts[1])
            if (dir in LEVEL_DIRS && isSafeFlatName(file)) return "$dir/$file"
        }
        return null
    }

    // -------------------------------------------------------------------------------------------- SAF folder support

    private data class SafEntry(val docId: String?, val name: String, val isDir: Boolean, val size: Long, val uri: Uri, val docFile: DocumentFile? = null)
    private data class SafFolder(val depth: Int, val entries: List<SafEntry>)

    private fun listSafChildren(treeUri: Uri, parentDocId: String): List<SafEntry>? {
        val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId)
        val proj = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE
        )
        return try {
            val out = ArrayList<SafEntry>()
            resolver.query(childrenUri, proj, null, null, null)?.use { c ->
                while (c.moveToNext()) {
                    val id = c.getString(0) ?: continue
                    val name = c.getString(1) ?: continue
                    val mime = c.getString(2) ?: ""
                    val sz = if (c.isNull(3)) -1L else c.getLong(3)
                    val isDir = mime == DocumentsContract.Document.MIME_TYPE_DIR
                    val uri = DocumentsContract.buildDocumentUriUsingTree(treeUri, id)
                    out.add(SafEntry(id, name, isDir, sz, uri))
                }
            }
            out
        } catch (e: Exception) {
            Log.w(TAG, "DocumentsContract query failed for $parentDocId: ${e.message}")
            null
        }
    }

    private fun collectSafFolders(treeUri: Uri, docId: String, depth: Int, out: MutableList<SafFolder>, topListing: MutableList<String>) {
        if (out.size >= MAX_SCAN_FOLDERS) return
        val kids = listSafChildren(treeUri, docId)
        if (kids == null) {
            if (depth == 0) {
                val tree = DocumentFile.fromTreeUri(context, treeUri)
                if (tree != null) collectDocFileFolders(tree, 0, out, topListing)
            }
            return
        }
        out.add(SafFolder(depth, kids))
        if (depth == 0) topListing.addAll(kids.map { if (it.isDir) "${it.name}/" else it.name })
        if (depth >= 2) return
        for (k in kids) {
            if (out.size >= MAX_SCAN_FOLDERS) break
            if (!k.isDir || k.docId == null) continue
            val up = k.name.uppercase(Locale.ROOT)
            if (up in LEVEL_DIRS || up.startsWith(".")) continue
            collectSafFolders(treeUri, k.docId, depth + 1, out, topListing)
        }
    }

    private fun collectDocFileFolders(dir: DocumentFile, depth: Int, out: MutableList<SafFolder>, topListing: MutableList<String>) {
        if (out.size >= MAX_SCAN_FOLDERS) return
        val rawKids = try { dir.listFiles() } catch (e: Exception) { emptyArray() }
        val kids = rawKids.mapNotNull { f ->
            val name = f.name ?: return@mapNotNull null
            SafEntry(null, name, f.isDirectory, f.length(), f.uri, f)
        }
        out.add(SafFolder(depth, kids))
        if (depth == 0) topListing.addAll(kids.map { if (it.isDir) "${it.name}/" else it.name })
        if (depth >= 2) return
        for (f in rawKids) {
            if (out.size >= MAX_SCAN_FOLDERS) break
            if (!f.isDirectory) continue
            val name = f.name ?: continue
            val up = name.uppercase(Locale.ROOT)
            if (up in LEVEL_DIRS || up.startsWith(".")) continue
            collectDocFileFolders(f, depth + 1, out, topListing)
        }
    }

    private fun importFromSafCandidates(
        treeUri: Uri?,
        candidates: List<SafFolder>,
        topListing: List<String>,
        expect: Int,
        status: Status
    ): Outcome {
        if (candidates.isEmpty() || topListing.isEmpty()) {
            return Outcome.Err(
                "The selected folder appears empty or Android blocked reading it. " +
                    "On Android 11+ some phones restrict the system folder picker (especially Download). " +
                    "Try \"Browse phone storage (direct)\" or \"Choose disc image\" instead."
            )
        }
        // 1. Extracted disc folder (contains SCUS_941.54 or SCES_009.67).
        var wrongRegionMsg: String? = null
        for (folder in candidates.sortedBy { it.depth }) {
            val byName = HashMap<String, SafEntry>()
            for (e in folder.entries) byName[normalizeIsoName(e.name)] = e
            val hasPal = byName[PAL_EXE]?.isDir == false
            val hasNtsc = byName[NTSC_EXE]?.isDir == false
            if (!hasPal && !hasNtsc) continue
            if (expect == 1 && !hasNtsc) { wrongRegionMsg = wrongRegionMessage(true, expect); continue }
            if (expect == 2 && !hasPal) { wrongRegionMsg = wrongRegionMessage(false, expect); continue }
            val usePal = when (expect) {
                2 -> true
                1 -> false
                else -> hasPal
            }
            return copySafExtractedFolder(treeUri, byName, usePal, status)
        }

        // 2. Folder containing disc images (.bin / .iso / .img / .mdf) or .zip archives.
        val imageUris = ArrayList<SafEntry>()
        for (folder in candidates.sortedBy { it.depth }) {
            val cues = folder.entries.filter { !it.isDir && it.name.lowercase(Locale.ROOT).endsWith(".cue") }
            val preferredNames = HashSet<String>()
            for (cue in cues) {
                try {
                    resolver.openInputStream(cue.uri)?.use { inp ->
                        parseCueFileName(readUpTo(inp, 65536).toString(Charsets.UTF_8))?.let { preferredNames.add(it.uppercase(Locale.ROOT)) }
                    }
                } catch (_: Exception) {}
            }
            val rawImgs = folder.entries.filter { !it.isDir && isRawDiscExt(it.name) }
                .sortedWith(compareByDescending<SafEntry> { it.name.uppercase(Locale.ROOT) in preferredNames }.thenByDescending { it.size })
            imageUris.addAll(rawImgs)
            val zips = folder.entries.filter { !it.isDir && it.name.lowercase(Locale.ROOT).endsWith(".zip") }
                .sortedByDescending { it.size }
            imageUris.addAll(zips)
        }
        if (imageUris.isNotEmpty()) {
            var lastErr: String? = null
            for (img in imageUris) {
                val res = importUriInner(img.uri, img.name, img.size, expect, status)
                if (res is Outcome.Ok) return res
                val msg = (res as Outcome.Err).message
                // If the user explicitly asked for one region and this folder held both, try the next image.
                if (expect != 0 && msg.contains("but you chose the")) { lastErr = msg; continue }
                return res
            }
            return Outcome.Err(lastErr ?: "No matching disc image found in the folder.")
        }

        if (wrongRegionMsg != null) return Outcome.Err(wrongRegionMsg)
        return Outcome.Err(missingFolderMessage(candidates.flatMap { it.entries.map { e -> e.name } }, topListing))
    }

    private fun copySafExtractedFolder(
        treeUri: Uri?,
        byName: Map<String, SafEntry>,
        usePal: Boolean,
        status: Status
    ): Outcome {
        val exeName = if (usePal) PAL_EXE else NTSC_EXE
        val jobs = ArrayList<Pair<Uri, File>>()
        var total = 0L
        val staging = prepareStaging(usePal)
        return try {
            byName[exeName]?.let { jobs.add(it.uri to File(staging, exeName)); if (it.size > 0) total += it.size }
            byName["SYSTEM.CNF"]?.let { if (!it.isDir) { jobs.add(it.uri to File(staging, "SYSTEM.CNF")); if (it.size > 0) total += it.size } }
            for (d in LEVEL_DIRS) {
                val dirEntry = byName[d]
                if (dirEntry == null || !dirEntry.isDir) continue
                val sub = File(staging, d)
                sub.mkdirs()
                val kids = listSafChildrenFromEntry(treeUri, dirEntry)
                for (k in kids) {
                    if (k.isDir) continue
                    val norm = normalizeIsoName(k.name)
                    if (!isSafeFlatName(norm)) continue
                    jobs.add(k.uri to File(sub, norm))
                    if (k.size > 0) total += k.size
                }
            }
            if (jobs.size < 9) {
                staging.deleteRecursively()
                return Outcome.Err("Found $exeName, but the level folders (S0..S3) are missing or empty in this folder.")
            }
            if (total > 0L) ensureSpace(total)?.let { staging.deleteRecursively(); return Outcome.Err(it) }
            // Write the executable last.
            jobs.sortBy { it.second.name == exeName && it.second.parentFile == staging }
            val buf = ByteArray(COPY_BUF)
            var done = 0L
            var lastReport = 0L
            for ((srcUri, outFile) in jobs) {
                val inp = resolver.openInputStream(srcUri)
                    ?: throw IllegalStateException("Cannot open ${outFile.name}")
                inp.use { input ->
                    FileOutputStream(outFile).use { out ->
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            out.write(buf, 0, n)
                            done += n
                            if (done - lastReport >= REPORT_STEP) {
                                lastReport = done
                                status.onStatus("Copying ${outFile.name} ... ${fmtMb(done)} of ${fmtMb(total)}", if (total > 0) done.toFloat() / total else -1f)
                            }
                        }
                    }
                }
            }
            finishExtractedStaging(staging, usePal, jobs.size, done)
        } catch (e: Exception) {
            staging.deleteRecursively()
            Outcome.Err("Failed to copy files from folder: ${e.message}")
        }
    }

    private fun listSafChildrenFromEntry(treeUri: Uri?, dirEntry: SafEntry): List<SafEntry> {
        if (treeUri != null && dirEntry.docId != null) {
            listSafChildren(treeUri, dirEntry.docId)?.let { return it }
        }
        val df = dirEntry.docFile ?: return emptyList()
        return try {
            df.listFiles().mapNotNull { f ->
                val n = f.name ?: return@mapNotNull null
                SafEntry(null, n, f.isDirectory, f.length(), f.uri, f)
            }
        } catch (_: Exception) {
            emptyList()
        }
    }

    // -------------------------------------------------------------------------------------------- local folder support

    private fun collectLocalFolders(dir: File, depth: Int, out: MutableList<File>, topListing: MutableList<String>) {
        if (out.size >= MAX_SCAN_FOLDERS) return
        val kids = dir.listFiles() ?: return
        out.add(dir)
        if (depth == 0) topListing.addAll(kids.map { if (it.isDirectory) "${it.name}/" else it.name })
        if (depth >= 2) return
        for (k in kids) {
            if (out.size >= MAX_SCAN_FOLDERS) break
            if (!k.isDirectory) continue
            val up = k.name.uppercase(Locale.ROOT)
            if (up in LEVEL_DIRS || up.startsWith(".")) continue
            collectLocalFolders(k, depth + 1, out, topListing)
        }
    }

    private fun importFromLocalCandidates(
        rootDir: File,
        candidates: List<File>,
        topListing: List<String>,
        expect: Int,
        status: Status
    ): Outcome {
        if (candidates.isEmpty() || topListing.isEmpty()) {
            return Outcome.Err("Folder is empty or cannot be read: ${rootDir.absolutePath}")
        }
        val sorted = candidates.sortedBy { it.absolutePath.count { c -> c == '/' } }
        // 1. Extracted disc folder (SCUS_941.54 / SCES_009.67).
        var wrongRegionMsg: String? = null
        for (dir in sorted) {
            val kids = dir.listFiles() ?: continue
            val byName = HashMap<String, File>()
            for (k in kids) byName[normalizeIsoName(k.name)] = k
            val hasPal = byName[PAL_EXE]?.isFile == true
            val hasNtsc = byName[NTSC_EXE]?.isFile == true
            if (!hasPal && !hasNtsc) continue
            if (expect == 1 && !hasNtsc) { wrongRegionMsg = wrongRegionMessage(true, expect); continue }
            if (expect == 2 && !hasPal) { wrongRegionMsg = wrongRegionMessage(false, expect); continue }
            val usePal = when (expect) {
                2 -> true
                1 -> false
                else -> hasPal
            }
            return copyLocalExtractedFolder(byName, usePal, status)
        }

        // 2. Disc images (.bin / .iso / .img / .mdf) or .zip archives.
        val images = ArrayList<File>()
        for (dir in sorted) {
            val kids = dir.listFiles() ?: continue
            val preferredNames = HashSet<String>()
            for (cue in kids.filter { it.isFile && it.name.lowercase(Locale.ROOT).endsWith(".cue") }) {
                try { parseCueFileName(cue.readText())?.let { preferredNames.add(it.uppercase(Locale.ROOT)) } } catch (_: Exception) {}
            }
            images.addAll(
                kids.filter { it.isFile && isRawDiscExt(it.name) }
                    .sortedWith(compareByDescending<File> { it.name.uppercase(Locale.ROOT) in preferredNames }.thenByDescending { it.length() })
            )
            images.addAll(
                kids.filter { it.isFile && it.name.lowercase(Locale.ROOT).endsWith(".zip") }
                    .sortedByDescending { it.length() }
            )
        }
        if (images.isNotEmpty()) {
            var lastErr: String? = null
            for (img in images) {
                val res = importLocalFileInner(img, expect, status)
                if (res is Outcome.Ok) return res
                val msg = (res as Outcome.Err).message
                if (expect != 0 && msg.contains("but you chose the")) { lastErr = msg; continue }
                return res
            }
            return Outcome.Err(lastErr ?: "No matching disc image found in ${rootDir.name}.")
        }

        if (wrongRegionMsg != null) return Outcome.Err(wrongRegionMsg)
        val allNames = sorted.flatMap { it.listFiles()?.map { f -> f.name } ?: emptyList() }
        return Outcome.Err(missingFolderMessage(allNames, topListing))
    }

    private fun copyLocalExtractedFolder(byName: Map<String, File>, usePal: Boolean, status: Status): Outcome {
        val exeName = if (usePal) PAL_EXE else NTSC_EXE
        val staging = prepareStaging(usePal)
        val jobs = ArrayList<Pair<File, File>>()
        var total = 0L
        return try {
            byName[exeName]?.let { jobs.add(it to File(staging, exeName)); total += it.length() }
            byName["SYSTEM.CNF"]?.let { if (it.isFile) { jobs.add(it to File(staging, "SYSTEM.CNF")); total += it.length() } }
            for (d in LEVEL_DIRS) {
                val subIn = byName[d]
                if (subIn == null || !subIn.isDirectory) continue
                val subOut = File(staging, d)
                subOut.mkdirs()
                for (k in subIn.listFiles() ?: emptyArray()) {
                    if (!k.isFile) continue
                    val norm = normalizeIsoName(k.name)
                    if (!isSafeFlatName(norm)) continue
                    jobs.add(k to File(subOut, norm))
                    total += k.length()
                }
            }
            if (jobs.size < 9) {
                staging.deleteRecursively()
                return Outcome.Err("Found $exeName, but the level folders (S0..S3) are missing or empty in this folder.")
            }
            if (total > 0L) ensureSpace(total)?.let { staging.deleteRecursively(); return Outcome.Err(it) }
            jobs.sortBy { it.second.name == exeName && it.second.parentFile == staging }
            val buf = ByteArray(COPY_BUF)
            var done = 0L
            var lastReport = 0L
            for ((src, dst) in jobs) {
                FileInputStream(src).use { input ->
                    FileOutputStream(dst).use { out ->
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            out.write(buf, 0, n)
                            done += n
                            if (done - lastReport >= REPORT_STEP) {
                                lastReport = done
                                status.onStatus("Copying ${dst.name} ... ${fmtMb(done)} of ${fmtMb(total)}", if (total > 0) done.toFloat() / total else -1f)
                            }
                        }
                    }
                }
            }
            finishExtractedStaging(staging, usePal, jobs.size, done)
        } catch (e: Exception) {
            staging.deleteRecursively()
            Outcome.Err("Failed to copy files: ${e.message}")
        }
    }

    // -------------------------------------------------------------------------------------------- staging & helpers

    private fun prepareStaging(usePal: Boolean): File {
        val staging = File(filesDir, if (usePal) "data-pal.importing" else "data.importing")
        staging.deleteRecursively()
        staging.mkdirs()
        return staging
    }

    private fun finishExtractedStaging(staging: File, usePal: Boolean, count: Int, bytes: Long): Outcome {
        val exeName = if (usePal) PAL_EXE else NTSC_EXE
        val exe = File(staging, exeName)
        if (!exe.isFile || exe.length() < 0x800) {
            staging.deleteRecursively()
            return Outcome.Err("$exeName is missing or incomplete.")
        }
        val head = peekFile(exe)
        if (head.size < 8 || String(head, 0, 8, Charsets.US_ASCII) != "PS-X EXE") {
            staging.deleteRecursively()
            return Outcome.Err("$exeName is not a valid PlayStation executable (corrupted or wrong file).")
        }
        var levelFiles = 0
        for (d in LEVEL_DIRS) {
            val sub = File(staging, d)
            if (sub.isDirectory) levelFiles += sub.listFiles()?.count { it.isFile } ?: 0
        }
        if (levelFiles < 8) {
            staging.deleteRecursively()
            return Outcome.Err("The level folders (S0..S3) are missing or incomplete (found only $levelFiles file(s)).")
        }
        val dest = File(filesDir, if (usePal) "data-pal" else "data")
        val backup = File(filesDir, if (usePal) "data-pal.old" else "data.old")
        backup.deleteRecursively()
        val hadOld = dest.exists()
        if (hadOld && !dest.renameTo(backup)) {
            staging.deleteRecursively()
            return Outcome.Err("Could not replace existing game folder (${dest.name}).")
        }
        if (!staging.renameTo(dest)) {
            if (hadOld) backup.renameTo(dest)
            staging.deleteRecursively()
            return Outcome.Err("Could not finalize game folder (${dest.name}).")
        }
        if (hadOld) backup.deleteRecursively()
        return Outcome.Ok(if (usePal) "pal" else "ntsc", count, bytes)
    }

    private fun makeNativeProgress(label: String, status: Status) = NativeBridge.Progress { done, total ->
        val frac = if (total > 0L) (done.toFloat() / total.toFloat()).coerceIn(0f, 1f) else -1f
        val text = if (total > 0L) "$label ... ${fmtMb(done)} of ${fmtMb(total)}" else "$label ... ${fmtMb(done)}"
        status.onStatus(text, frac)
    }

    private fun copyStreamToFile(src: InputStream, dst: File, total: Long, label: String, status: Status): Long {
        val buf = ByteArray(COPY_BUF)
        var done = 0L
        var lastReport = 0L
        FileOutputStream(dst).use { out ->
            while (true) {
                val n = src.read(buf)
                if (n <= 0) break
                out.write(buf, 0, n)
                done += n
                if (done - lastReport >= REPORT_STEP) {
                    lastReport = done
                    val text = if (total > 0L) "$label ... ${fmtMb(done)} of ${fmtMb(total)}" else "$label ... ${fmtMb(done)}"
                    val frac = if (total > 0L) (done.toFloat() / total.toFloat()).coerceIn(0f, 1f) else -1f
                    status.onStatus(text, frac)
                }
            }
        }
        return done
    }

    private fun ensureSpace(needed: Long): String? {
        val free = filesDir.usableSpace
        if (needed > 0L && free > 0L && free < needed + (24L shl 20)) {
            return "Not enough free storage space. Needs about ${fmtMb(needed)}, only ${fmtMb(free)} available."
        }
        return null
    }

    private fun displayName(uri: Uri): String {
        try {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (c.moveToFirst() && !c.isNull(0)) return File(c.getString(0)).name
            }
        } catch (_: Exception) {}
        return uri.lastPathSegment?.let { File(it).name } ?: ""
    }

    private fun fileSize(uri: Uri): Long {
        try {
            resolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)?.use { c ->
                if (c.moveToFirst() && !c.isNull(0)) return c.getLong(0)
            }
        } catch (_: Exception) {}
        return -1L
    }

    private fun peekUri(uri: Uri): ByteArray {
        return try {
            resolver.openInputStream(uri)?.use { readUpTo(it, 16) } ?: ByteArray(0)
        } catch (_: Exception) {
            ByteArray(0)
        }
    }

    private fun peekFile(file: File): ByteArray {
        return try {
            FileInputStream(file).use { readUpTo(it, 16) }
        } catch (_: Exception) {
            ByteArray(0)
        }
    }

    private fun readUpTo(inp: InputStream, max: Int): ByteArray {
        val buf = ByteArray(max)
        var got = 0
        while (got < max) {
            val n = inp.read(buf, got, max - got)
            if (n <= 0) break
            got += n
        }
        return if (got == max) buf else buf.copyOf(got)
    }

    private fun resolveSiblingFile(dir: File?, fileName: String): File? {
        if (dir == null || !dir.isDirectory) return null
        val direct = File(dir, fileName)
        if (direct.isFile) return direct
        val want = fileName.uppercase(Locale.ROOT)
        return dir.listFiles()?.firstOrNull { it.isFile && it.name.uppercase(Locale.ROOT) == want }
    }

    private fun missingFolderMessage(allNames: List<String>, topListing: List<String>): String {
        if (allNames.any { normalizeIsoName(it) == JP_EXE }) return JP_MSG
        val bad = allNames.firstOrNull { isUnsupportedExt(it) }
        if (bad != null) {
            val tag = extToTag(bad)
            if (tag != null) return unsupportedMessage(tag, bad)
        }
        val preview = topListing.take(10).joinToString(", ") + if (topListing.size > 10) ", ..." else ""
        return "No Crash Bandicoot 2 files ($NTSC_EXE / $PAL_EXE) or disc image (.bin, .iso, .img, .mdf, .zip) found in this folder. Found: $preview"
    }

    private fun wrongRegionMessage(foundPal: Boolean, expect: Int): String {
        val foundName = if (foundPal) "European (PAL)" else "American (USA / NTSC-U)"
        val wantName = if (expect == 2) "European (PAL)" else "American (USA / NTSC-U)"
        return "This is the $foundName release, but you selected $wantName. Switch Release to Detect (or $foundName) and try again."
    }

    private sealed class NativeRes {
        data class Done(val outcome: Outcome) : NativeRes()
        data class Fallback(val reason: String) : NativeRes()
    }

    private fun parseNative(raw: String): NativeRes {
        val parts = raw.split('\t')
        return when (parts.firstOrNull()) {
            "OK" -> {
                val region = parts.getOrElse(1) { "ntsc" }
                val files = parts.getOrNull(2)?.toIntOrNull() ?: 0
                val bytes = parts.getOrNull(3)?.toLongOrNull() ?: 0L
                NativeRes.Done(Outcome.Ok(region, files, bytes))
            }
            "FALLBACK" -> NativeRes.Fallback(parts.drop(1).joinToString("\t").ifEmpty { "direct read unsupported" })
            "ERR" -> NativeRes.Done(Outcome.Err(parts.drop(1).joinToString("\t").ifEmpty { "The disc could not be imported." }))
            else -> NativeRes.Done(if (raw.isEmpty()) Outcome.Ok("ntsc", 0, 0L) else Outcome.Err(raw))
        }
    }

    companion object {
        private const val TAG = "CB2Import"
        private const val NTSC_EXE = "SCUS_941.54"
        private const val PAL_EXE = "SCES_009.67"
        private const val JP_EXE = "SCPS_100.47"
        private val LEVEL_DIRS = setOf("S0", "S1", "S2", "S3")
        private const val COPY_BUF = 1 shl 20
        private const val REPORT_STEP = 2L shl 20
        private const val MAX_SCAN_FOLDERS = 40
        private const val JP_MSG =
            "This is the Japanese release (SCPS-10047), which is not supported yet. Only American (NTSC-U, SCUS-94154) and European (PAL, SCES-00967) releases are supported."

        fun isRawDiscExt(name: String): Boolean {
            val l = name.lowercase(Locale.ROOT)
            return l.endsWith(".bin") || l.endsWith(".iso") || l.endsWith(".img") || l.endsWith(".mdf")
        }

        fun isBrowsableFile(name: String): Boolean =
            isRawDiscExt(name) || extToTag(name) != null

        private fun isUnsupportedExt(name: String): Boolean {
            val t = extToTag(name) ?: return false
            return t != "ZIP" && t != "CUE"
        }

        private fun extToTag(name: String): String? {
            val l = name.lowercase(Locale.ROOT)
            return when {
                l.endsWith(".zip") -> "ZIP"
                l.endsWith(".cue") -> "CUE"
                l.endsWith(".7z") -> "7Z"
                l.endsWith(".rar") -> "RAR"
                l.endsWith(".gz") -> "GZ"
                l.endsWith(".chd") -> "CHD"
                l.endsWith(".ecm") -> "ECM"
                l.endsWith(".pbp") -> "PBP"
                l.endsWith(".mds") -> "MDS"
                l.endsWith(".ccd") -> "CCD"
                l.endsWith(".sub") -> "SUB"
                else -> null
            }
        }

        private fun detectFormatTag(h: ByteArray, name: String): String? {
            if (h.size >= 4 && h[0] == 0x50.toByte() && h[1] == 0x4B.toByte() && (h[2] == 3.toByte() || h[2] == 5.toByte() || h[2] == 7.toByte())) return "ZIP"
            if (h.size >= 6 && h[0] == 0x37.toByte() && h[1] == 0x7A.toByte() && h[2] == 0xBC.toByte() && h[3] == 0xAF.toByte() && h[4] == 0x27.toByte() && h[5] == 0x1C.toByte()) return "7Z"
            if (h.size >= 4 && h[0] == 'R'.code.toByte() && h[1] == 'a'.code.toByte() && h[2] == 'r'.code.toByte() && h[3] == '!'.code.toByte()) return "RAR"
            if (h.size >= 2 && h[0] == 0x1F.toByte() && h[1] == 0x8B.toByte()) return "GZ"
            if (h.size >= 8 && String(h, 0, 8, Charsets.US_ASCII) == "MComprHD") return "CHD"
            if (h.size >= 4 && h[0] == 'E'.code.toByte() && h[1] == 'C'.code.toByte() && h[2] == 'M'.code.toByte() && h[3] == 0.toByte()) return "ECM"
            if (h.size >= 4 && h[0] == 0.toByte() && h[1] == 'P'.code.toByte() && h[2] == 'B'.code.toByte() && h[3] == 'P'.code.toByte()) return "PBP"
            if (h.size >= 5 && String(h, 0, 5, Charsets.US_ASCII).equals("FILE ", ignoreCase = true)) return "CUE"
            if (h.size >= 7 && String(h, 0, 7, Charsets.US_ASCII) == "MEDIA D") return "MDS"
            if (h.size >= 9 && String(h, 0, 9, Charsets.US_ASCII) == "[CloneCD]") return "CCD"
            return extToTag(name)
        }

        private fun unsupportedMessage(tag: String, name: String): String = when (tag) {
            "7Z" -> "\"$name\" is a 7-Zip (.7z) archive. Extract it first (e.g. with ZArchiver), then pick the .bin or .iso file inside."
            "RAR" -> "\"$name\" is a RAR (.rar) archive. Extract it first (e.g. with ZArchiver), then pick the .bin or .iso file inside."
            "GZ" -> "\"$name\" is a gzip (.gz) archive. Extract it first, then pick the .bin or .iso file inside."
            "CHD" -> "\"$name\" is a CHD compressed image, which is not supported directly. Convert it to .bin/.cue or .iso first."
            "ECM" -> "\"$name\" is an ECM compressed image (.bin.ecm), which is not supported directly. Decompress it to .bin first (e.g. with ZArchiver / unecm)."
            "PBP" -> "\"$name\" is a PSP EBOOT.PBP image, which is not supported directly. Convert it to .bin or .iso first."
            "MDS" -> "\"$name\" is an .mds descriptor. Pick the large .mdf file next to it."
            "CCD" -> "\"$name\" is a .ccd descriptor. Pick the large .img file next to it."
            "SUB" -> "\"$name\" is a .sub subchannel file. Pick the large .img or .bin file next to it."
            else -> "\"$name\" is in an unsupported format ($tag)."
        }

        fun normalizeIsoName(raw: String): String {
            var s = raw.trim().uppercase(Locale.ROOT)
            val semi = s.indexOf(';')
            if (semi >= 0) s = s.substring(0, semi)
            if (s.endsWith('.')) s = s.dropLast(1)
            return s
        }

        private fun isSafeFlatName(name: String): Boolean =
            name.isNotEmpty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\\') && name.none { it.code < 32 }

        fun parseCueFileName(text: String): String? {
            for (rawLine in text.lineSequence()) {
                val line = rawLine.trim()
                if (!line.uppercase(Locale.ROOT).startsWith("FILE")) continue
                if (line.length > 4 && !line[4].isWhitespace()) continue
                val rest = line.substring(4).trim()
                val rawName = if (rest.startsWith('"')) {
                    val end = rest.indexOf('"', 1)
                    if (end <= 1) continue
                    rest.substring(1, end)
                } else {
                    rest.takeWhile { !it.isWhitespace() }
                }
                val base = rawName.replace('\\', '/').substringAfterLast('/')
                if (base.isNotEmpty()) return base
            }
            return null
        }

        fun fmtMb(bytes: Long): String = String.format(Locale.US, "%.1f MB", bytes / 1048576.0)
    }
}
