package dev.canlog.canlog_app

import android.content.ContentValues
import android.net.Uri
import android.provider.MediaStore
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.MethodChannel
import java.io.File

/**
 * OCULUS keeps the CSV/JSON dumps in the phone's Downloads folder through
 * MediaStore (Android 10+): no storage permission, and the app sees and
 * removes only the files it made itself.
 */
class MainActivity : FlutterActivity() {
    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, "oculus/downloads")
            .setMethodCallHandler { call, result ->
                // Copies may be large: off the UI thread, the answer back on it.
                Thread {
                    try {
                        val answer: Any? = when (call.method) {
                            "save" -> save(
                                call.argument<String>("path")!!,
                                call.argument<String>("name")!!,
                                call.argument<String>("mime")!!,
                            )
                            "list" -> list()
                            "delete" -> delete(call.argument<List<String>>("names")!!)
                            else -> null
                        }
                        runOnUiThread {
                            if (call.method in setOf("save", "list", "delete")) result.success(answer)
                            else result.notImplemented()
                        }
                    } catch (e: Exception) {
                        runOnUiThread { result.error("downloads", e.message, null) }
                    }
                }.start()
            }
    }

    private val downloads: Uri = MediaStore.Downloads.EXTERNAL_CONTENT_URI

    /** The entries of this app in Downloads with this display name. */
    private fun find(name: String): List<Uri> {
        val found = mutableListOf<Uri>()
        contentResolver.query(
            downloads,
            arrayOf(MediaStore.Downloads._ID),
            "${MediaStore.Downloads.DISPLAY_NAME} = ?",
            arrayOf(name),
            null,
        )?.use { c ->
            while (c.moveToNext()) {
                found.add(Uri.withAppendedPath(downloads, c.getLong(0).toString()))
            }
        }
        return found
    }

    /** Copies a file of the app into Downloads, replacing one of the same name. */
    private fun save(path: String, name: String, mime: String): String {
        find(name).forEach { contentResolver.delete(it, null, null) }
        val values = ContentValues().apply {
            put(MediaStore.Downloads.DISPLAY_NAME, name)
            put(MediaStore.Downloads.MIME_TYPE, mime)
            put(MediaStore.Downloads.IS_PENDING, 1)
        }
        val uri = contentResolver.insert(downloads, values)
            ?: throw IllegalStateException("Downloads refused $name")
        contentResolver.openOutputStream(uri)!!.use { out ->
            File(path).inputStream().use { it.copyTo(out, 1 shl 16) }
        }
        values.clear()
        values.put(MediaStore.Downloads.IS_PENDING, 0)
        contentResolver.update(uri, values, null, null)
        return uri.toString()
    }

    /** Display names of this app's files in Downloads. */
    private fun list(): List<String> {
        val names = mutableListOf<String>()
        contentResolver.query(downloads, arrayOf(MediaStore.Downloads.DISPLAY_NAME), null, null, null)
            ?.use { c -> while (c.moveToNext()) names.add(c.getString(0)) }
        return names
    }

    /** Removes this app's files of these names; returns how many went. */
    private fun delete(names: List<String>): Int =
        names.sumOf { name -> find(name).sumOf { contentResolver.delete(it, null, null) } }
}
