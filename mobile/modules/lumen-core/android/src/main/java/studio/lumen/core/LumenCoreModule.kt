package studio.lumen.core

import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.ColorSpace
import android.graphics.Matrix
import android.media.ExifInterface
import android.net.Uri
import android.os.SystemClock
import android.util.Log
import androidx.core.content.FileProvider
import expo.modules.kotlin.exception.CodedException
import expo.modules.kotlin.exception.Exceptions
import expo.modules.kotlin.functions.Coroutine
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition
import java.io.File
import java.io.IOException
import java.util.concurrent.Executors
import kotlin.math.max
import kotlin.math.roundToInt
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.withContext

class LumenCoreModule : Module() {
  // One photo at a time: each needs a few hundred MB. Its own thread, so other modules' calls don't wait.
  private val darkroom = Executors.newSingleThreadExecutor().asCoroutineDispatcher()

  // The core reads .cube files, which it cannot do inside the APK: unpacked once per installed version.
  private val films: String by lazy {
    val context = appContext.reactContext ?: throw Exceptions.ReactContextLost()
    val installed = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime
    val root = context.noBackupFilesDir
    val dir = File(root, "films-$installed")
    if (!dir.isDirectory) {
      root.listFiles { f -> f.name.startsWith("films-") }?.forEach { it.deleteRecursively() }
      val part = File(root, "films-part").apply { mkdirs() }
      for (name in context.assets.list("films").orEmpty())
        context.assets.open("films/$name").use { from -> File(part, name).outputStream().use { from.copyTo(it) } }
      if (!part.renameTo(dir)) throw IOException("Cannot unpack the films")
    }
    dir.path
  }

  override fun definition() = ModuleDefinition {
    Name("LumenCore")

    Function("films") {
      nativeFilms().trim().lines().map { line ->
        val (key, name, category, iso, halation) = line.split('\t')
        mapOf("key" to key, "name" to name, "category" to category, "iso" to iso.toInt(),
          "halation" to halation.toInt(), "bloom" to line.substringAfterLast('\t').toInt())
      }
    }

    Function("table") { film: String -> nativeTable(films, film) }

    AsyncFunction("develop") Coroutine { input: String, output: String, film: String, grade: Map<String, Double>, maxSide: Int, raw: String?, zoom: Double? ->
      withContext(darkroom) {
        val start = SystemClock.elapsedRealtime()
        try {
          val photo = load(path(input), maxSide)
          nativeDevelop(photo, raw?.let(::path), orientation(path(input)), max(1.0, zoom ?: 1.0), films, film, grade.keys.toTypedArray(), grade.values.toDoubleArray())
          val target = File(path(output))
          val part = File("${target.path}.part")  // the roll never sees half a file
          val written = part.outputStream().use { photo.compress(Bitmap.CompressFormat.JPEG, 95, it) }
          if (written) runCatching { copyTime(path(input), part.path) }
          if (!written || !part.renameTo(target)) throw IOException("Cannot write the photo")
          val size = photo.width to photo.height
          photo.recycle()
          val ms = (SystemClock.elapsedRealtime() - start).toInt()
          Log.i("Lumen", "Developed ${size.first} x ${size.second}${if (raw == null) "" else " from RAW"} in $ms ms")
          mapOf("width" to size.first, "height" to size.second, "ms" to ms)
        } catch (e: OutOfMemoryError) {
          throw DevelopException("Not enough memory to develop this photo", e)
        } catch (e: Exception) {
          throw DevelopException(e.message ?: "Cannot develop this photo", e)
        }
      }
    }

    // One share sheet for any number of photos (expo-sharing takes one). The provider is expo-file-system's.
    Function("share") { photos: List<String> ->
      val activity = appContext.throwingActivity
      val uris = photos.map { FileProvider.getUriForFile(activity, "${activity.packageName}.FileSystemFileProvider", File(path(it))) }
      val send = if (uris.size == 1) Intent(Intent.ACTION_SEND).putExtra(Intent.EXTRA_STREAM, uris[0])
        else Intent(Intent.ACTION_SEND_MULTIPLE).putParcelableArrayListExtra(Intent.EXTRA_STREAM, ArrayList(uris))
      activity.startActivity(Intent.createChooser(send.setType("image/jpeg").addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION), null))
    }

    OnDestroy { darkroom.close() }
  }

  private fun path(uri: String) = if (uri.startsWith("file:")) Uri.parse(uri).path!! else uri

  /** The developed photo keeps the moment it was taken, so the phone's gallery sorts it there. */
  private fun copyTime(from: String, to: String) {
    val camera = ExifInterface(from)
    val photo = ExifInterface(to)
    for (tag in listOf(ExifInterface.TAG_DATETIME, ExifInterface.TAG_DATETIME_ORIGINAL, ExifInterface.TAG_DATETIME_DIGITIZED))
      camera.getAttribute(tag)?.let { photo.setAttribute(tag, it) }
    photo.saveAttributes()
  }

  private fun orientation(path: String) = ExifInterface(path).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)

  /** The photo upright, in sRGB, at most maxSide pixels on its long side. */
  private fun load(path: String, maxSide: Int): Bitmap {
    val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeFile(path, o)
    val long = max(o.outWidth, o.outHeight)
    if (long <= 0 || maxSide < 1) throw IOException("Cannot read the photo")
    o.inJustDecodeBounds = false
    o.inSampleSize = 1
    while (long / (o.inSampleSize * 2) >= maxSide) o.inSampleSize *= 2
    o.inMutable = true
    o.inPreferredConfig = Bitmap.Config.ARGB_8888
    o.inPreferredColorSpace = ColorSpace.get(ColorSpace.Named.SRGB)
    val raw = BitmapFactory.decodeFile(path, o) ?: throw IOException("Cannot read the photo")
    val orientation = orientation(path)
    val quarters = when (orientation) {
      ExifInterface.ORIENTATION_ROTATE_90 -> 1
      ExifInterface.ORIENTATION_ROTATE_180 -> 2
      ExifInterface.ORIENTATION_ROTATE_270 -> 3
      else -> 0
    }
    // The app's own photos only need turning, which Android's canvas does ten times slower.
    if (quarters > 0 && max(raw.width, raw.height) <= maxSide && raw.config == Bitmap.Config.ARGB_8888) {
      val (w, h) = if (quarters == 2) raw.width to raw.height else raw.height to raw.width
      return Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888, false).also { nativeTurn(raw, it, quarters); raw.recycle() }
    }
    val m = Matrix()
    val scale = maxSide.toFloat() / max(raw.width, raw.height)
    if (scale < 1) m.postScale((raw.width * scale).roundToInt() / raw.width.toFloat(), (raw.height * scale).roundToInt() / raw.height.toFloat())
    when (orientation) {
      ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> m.postScale(-1f, 1f)
      ExifInterface.ORIENTATION_ROTATE_180 -> m.postRotate(180f)
      ExifInterface.ORIENTATION_FLIP_VERTICAL -> m.postScale(1f, -1f)
      ExifInterface.ORIENTATION_TRANSPOSE -> { m.postRotate(90f); m.postScale(-1f, 1f) }
      ExifInterface.ORIENTATION_ROTATE_90 -> m.postRotate(90f)
      ExifInterface.ORIENTATION_TRANSVERSE -> { m.postRotate(270f); m.postScale(-1f, 1f) }
      ExifInterface.ORIENTATION_ROTATE_270 -> m.postRotate(270f)
    }
    var photo = if (m.isIdentity) raw else Bitmap.createBitmap(raw, 0, 0, raw.width, raw.height, m, true).also { if (it !== raw) raw.recycle() }
    if (!photo.isMutable || photo.config != Bitmap.Config.ARGB_8888)
      photo = photo.copy(Bitmap.Config.ARGB_8888, true).also { photo.recycle() }
    return photo
  }

  private external fun nativeFilms(): String
  private external fun nativeTable(films: String, film: String): ByteArray
  private external fun nativeTurn(from: Bitmap, to: Bitmap, quarters: Int)
  private external fun nativeDevelop(photo: Bitmap, raw: String?, orientation: Int, zoom: Double, films: String, film: String,
    keys: Array<String>, values: DoubleArray)

  companion object {
    init { System.loadLibrary("lumencore") }
  }
}

private class DevelopException(message: String, cause: Throwable) : CodedException("ERR_DEVELOP", message, cause)
