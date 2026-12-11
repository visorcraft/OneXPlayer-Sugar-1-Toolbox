package com.visorcraft.sugar1toolbox.record

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.MediaRecorder
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Environment
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.util.DisplayMetrics
import android.view.Display
import com.visorcraft.sugar1toolbox.R
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

data class RecordUiState(
    val state: RecordState = RecordState.Idle,
    val outputPath: String? = null,
)

class RecordService : Service() {
    private val mainHandler = Handler(Looper.getMainLooper())
    private var projection: MediaProjection? = null
    private var virtualDisplay: VirtualDisplay? = null
    private var recorder: MediaRecorder? = null
    private var outputFile: File? = null
    private var finalOutputFile: File? = null
    private var recorderStarted = false
    private var stopping = false

    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            if (!stopping) finishRecording(null, projectionAlreadyStopped = true)
        }
    }

    override fun onCreate() {
        super.onCreate()
        NotificationChannel(
            CHANNEL_ID,
            "Screen recording",
            NotificationManager.IMPORTANCE_LOW,
        ).also {
            getSystemService(NotificationManager::class.java).createNotificationChannel(it)
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_STOP -> finishRecording(null)
            ACTION_START -> startRecording(intent)
            else -> if (controller.state !is RecordState.Recording) stopSelf()
        }
        return START_NOT_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        if (!stopping && (projection != null || recorder != null ||
                controller.state is RecordState.Recording)
        ) {
            finishRecording(null)
        }
        super.onDestroy()
    }

    private fun startRecording(intent: Intent) {
        if (!shouldStartForConsent(controller.state)) {
            stopSelf()
            return
        }

        try {
            startForeground(
                NOTIFICATION_ID,
                createNotification(),
                ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION,
            )
        } catch (e: Exception) {
            failRecording("Could not start the recording service: ${errorMessage(e)}")
            return
        }

        val displayId = intent.getIntExtra(EXTRA_DISPLAY_ID, Display.DEFAULT_DISPLAY)

        try {
            val resultCode = intent.getIntExtra(EXTRA_RESULT_CODE, Activity.RESULT_CANCELED)
            val resultData = intent.getParcelableExtra(EXTRA_RESULT_DATA, Intent::class.java)
            if (resultCode != Activity.RESULT_OK || resultData == null) {
                onConsentDenied()
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf()
                return
            }

            val acquired = getSystemService(MediaProjectionManager::class.java)
                .getMediaProjection(resultCode, resultData)
                ?: throw IllegalStateException("Android returned no media projection")
            projection = acquired
            acquired.registerCallback(projectionCallback, mainHandler)
            if (!controller.onConsentGranted(displayId)) {
                failRecording("Recording consent is no longer pending")
                return
            }
            publishState()
            startRecorder()
        } catch (e: Exception) {
            failRecording("Recording failed: ${errorMessage(e)}")
        }
    }

    private fun startRecorder() {
        val display = getSystemService(DisplayManager::class.java)
            .getDisplay(Display.DEFAULT_DISPLAY)
            ?: throw IllegalStateException("Default display is unavailable")
        val metrics = DisplayMetrics()
        @Suppress("DEPRECATION")
        display.getRealMetrics(metrics)
        val width = metrics.widthPixels and -2
        val height = metrics.heightPixels and -2
        if (width <= 0 || height <= 0) throw IllegalStateException("Default display has no size")

        val directory = recordingDirectory(this)
        if (!directory.isDirectory && !directory.mkdirs()) {
            throw IllegalStateException("Could not create ${directory.absolutePath}")
        }
        val finalFile = File(
            directory,
            "toolbox-${SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US).format(Date())}.mp4",
        )
        if (!deleteStaleTemporaryRecordings(directory)) {
            throw IllegalStateException("Could not delete a partial recording from an earlier run")
        }
        val file = temporaryRecordingFile(finalFile)
        outputFile = file
        finalOutputFile = finalFile

        val mediaRecorder = MediaRecorder(this)
        recorder = mediaRecorder
        mediaRecorder.setOnErrorListener { _, what, extra ->
            mainHandler.post {
                if (!stopping) failRecording("MediaRecorder error $what/$extra")
            }
        }
        mediaRecorder.setVideoSource(MediaRecorder.VideoSource.SURFACE)
        mediaRecorder.setOutputFormat(MediaRecorder.OutputFormat.MPEG_4)
        mediaRecorder.setVideoEncoder(MediaRecorder.VideoEncoder.H264)
        mediaRecorder.setVideoSize(width, height)
        mediaRecorder.setVideoFrameRate(30)
        mediaRecorder.setVideoEncodingBitRate(8_000_000)
        mediaRecorder.setOutputFile(file)
        mediaRecorder.prepare()

        virtualDisplay = projection?.createVirtualDisplay(
            "Toolbox screen recording",
            width,
            height,
            metrics.densityDpi,
            DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
            mediaRecorder.surface,
            null,
            null,
        ) ?: throw IllegalStateException("Media projection is unavailable")
        mediaRecorder.start()
        recorderStarted = true
        publishState()
    }

    private fun failRecording(reason: String) {
        finishRecording(reason)
    }

    private fun finishRecording(reason: String?, projectionAlreadyStopped: Boolean = false) {
        if (stopping) return
        stopping = true
        var failure = reason

        try {
            if (recorderStarted) {
                try {
                    recorder?.stop()
                } catch (e: Exception) {
                    if (failure == null) failure = "Could not finish the recording: ${errorMessage(e)}"
                }
            }
            recorderStarted = false
            try {
                virtualDisplay?.release()
            } catch (e: Exception) {
                if (failure == null) failure = "Could not release the virtual display: ${errorMessage(e)}"
            } finally {
                virtualDisplay = null
            }
            try {
                recorder?.release()
            } catch (e: Exception) {
                if (failure == null) failure = "Could not release the media recorder: ${errorMessage(e)}"
            } finally {
                recorder = null
            }

            projection?.let {
                try {
                    it.unregisterCallback(projectionCallback)
                    if (!projectionAlreadyStopped) it.stop()
                } catch (e: Exception) {
                    if (failure == null) failure = "Could not stop media projection: ${errorMessage(e)}"
                }
            }
            projection = null

            val file = outputFile
            val finalFile = finalOutputFile
            if (failure == null && file != null && finalFile != null && !file.renameTo(finalFile)) {
                failure = "Could not save the finished recording"
            }
            if (shouldDeletePartialFile(failure)) {
                if (file != null && file.exists() && !file.delete()) {
                    failure += " The partial file could not be deleted."
                }
                controller.onError(requireNotNull(failure))
                lastOutputPath = null
            } else {
                lastOutputPath = if (controller.stop()) finalFile?.absolutePath else null
            }
        } finally {
            stopping = false
            outputFile = null
            finalOutputFile = null
            publishState()
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
        }
    }

    private fun createNotification(): Notification = Notification.Builder(this, CHANNEL_ID)
        .setContentTitle("Toolbox screen recording")
        .setContentText("Recording the main panel (display 0).")
        .setSmallIcon(R.mipmap.ic_launcher)
        .setCategory(Notification.CATEGORY_SERVICE)
        .setOngoing(true)
        .build()

    companion object {
        private const val TAG = "RecordService"
        private const val CHANNEL_ID = "screen_recording"
        private const val NOTIFICATION_ID = 42
        private const val ACTION_START = "com.visorcraft.sugar1toolbox.action.START_RECORDING"
        private const val ACTION_STOP = "com.visorcraft.sugar1toolbox.action.STOP_RECORDING"
        private const val EXTRA_RESULT_CODE = "result_code"
        private const val EXTRA_RESULT_DATA = "result_data"
        private const val EXTRA_DISPLAY_ID = "display_id"

        private val controller = RecordController()
        private val mutableUiState = MutableStateFlow(RecordUiState())
        private var lastOutputPath: String? = null

        val uiState: StateFlow<RecordUiState> = mutableUiState.asStateFlow()

        fun recordingDirectory(context: Context): File =
            context.getExternalFilesDir(Environment.DIRECTORY_MOVIES)
                ?: File(context.filesDir, Environment.DIRECTORY_MOVIES)

        fun requestStart(displayId: Int): Boolean {
            if (!controller.start(displayId)) return false
            lastOutputPath = null
            publishState()
            return true
        }

        fun startIntent(context: Context, resultCode: Int, resultData: Intent, displayId: Int): Intent =
            Intent(context, RecordService::class.java)
                .setAction(ACTION_START)
                .putExtra(EXTRA_RESULT_CODE, resultCode)
                .putExtra(EXTRA_RESULT_DATA, resultData)
                .putExtra(EXTRA_DISPLAY_ID, displayId)

        fun canAcceptConsent(): Boolean = shouldStartForConsent(controller.state)

        fun onConsentDenied() {
            if (controller.onConsentDenied()) publishState()
        }

        fun onStartError(reason: String) {
            if (controller.onError(reason)) publishState()
        }

        fun stop(context: Context) {
            context.startService(Intent(context, RecordService::class.java).setAction(ACTION_STOP))
        }

        private fun publishState() {
            mutableUiState.value = RecordUiState(controller.state, lastOutputPath)
        }

        private fun errorMessage(error: Exception): String =
            error.message ?: error.javaClass.simpleName
    }
}
