package com.adasmiles.drive.offroad

import com.adasmiles.contracts.OffRoadRecording
import com.adasmiles.contracts.RecorderState
import com.adasmiles.drive.camera.Frame
import kotlinx.coroutines.flow.Flow

/**
 * Takes down what the camera and the sensors deliver, for later training. Calls come from many threads and never wait.
 * Motion and turning in body axes: x viewing direction of the phone, y right, z down.
 */
internal interface OffRoadRecorder {
    val state: RecorderState
    /** Begins a recording of its own. Called only after a touch of the driver. */
    fun start(about: RecordingInfo)
    fun stop()
    /** The phone is hot: nothing is taken down until it has cooled. */
    fun pause(hot: Boolean)
    /** Every picture of the camera, on the vision thread. The buffers belong to the camera: copy what is needed. */
    fun picture(frame: Frame)
    fun accel(nanos: Long, x: Float, y: Float, z: Float)
    fun gyro(nanos: Long, x: Float, y: Float, z: Float)
    fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float)
    fun pressure(nanos: Long, hpa: Float)
    /** One line of slam.csv as numbers in the order of its columns, [SLAM_COLUMNS]; about 20 per second. */
    fun slam(row: DoubleArray)
    /** Ends everything; what was recorded stays. */
    fun close()

    companion object {
        const val SLAM_COLUMNS = "t,state,piece,x,y,z,qw,qx,qy,qz,vx,vy,vz,place_sigma,heading_sigma,size_sigma"
    }
}

/** What info.json tells about a recording. No names, no places. */
internal class RecordingInfo(val appVersion: String, val phone: String, val rotation: Int)

/** The recordings on the phone. */
internal interface RecordingStore {
    val all: Flow<List<OffRoadRecording>>
    suspend fun delete(id: String)
    suspend fun deleteAll()
    /** Content address of one zip file, or null on error. */
    suspend fun share(id: String): String?
}
