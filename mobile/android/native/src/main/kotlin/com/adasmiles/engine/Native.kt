package com.adasmiles.engine

import java.nio.ByteBuffer

/** Entry points of libmiles.so. Handles are pointers: use the classes in Engine.kt. */
internal object Native {
    init { System.loadLibrary("miles") }

    // Live drive
    external fun engineCreate(): Long
    external fun engineStart(h: Long, detector: String, signs: String, facing: String, scene: String, closerLooks: Int, threads: Int): Boolean
    /** car: width, lens to bumper, lens offset. warn: sensitivity, speed margin, six switches (0/1). */
    external fun engineConfigure(h: Long, car: FloatArray, warn: FloatArray)
    external fun engineTier(h: Long, tier: Int, street: Int)
    external fun engineSurroundings(h: Long, on: Boolean)
    external fun engineCameraOnly(h: Long, road: String, threads: Int): Boolean
    external fun engineImu(h: Long, nanos: Long, ax: Float, ay: Float, az: Float, gx: Float, gy: Float, gz: Float)
    /** NaN = value missing. */
    external fun engineGps(h: Long, nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float,
                           heading: Float, accuracy: Float, speedAccuracy: Float)
    external fun enginePressure(h: Long, nanos: Long, hpa: Float)
    external fun enginePicture(h: Long, nanos: Long, y: ByteBuffer, u: ByteBuffer, v: ByteBuffer,
                               yStride: Int, uvStride: Int, uvStep: Int, width: Int, height: Int, rotation: Int,
                               fx: Float, fy: Float, cx: Float, cy: Float, exposure: Long, readout: Long): Boolean
    external fun enginePose(h: Long): FloatArray
    external fun engineRestorePose(h: Long, pose: FloatArray)
    external fun engineRecalibrate(h: Long)
    external fun engineStartTrip(h: Long, path: String, info: String): Boolean
    external fun engineStopTrip(h: Long): Boolean

    // Off-road mode of the live drive. While it is off everything answers null or false.
    /** keepWay: when it ends, the file of the way stays; when it begins, the way in the file belongs to this drive. */
    external fun engineOffRoad(h: Long, on: Boolean, keepWay: Boolean, wayFile: String, groundModel: String, kept: FloatArray?, threads: Int): Boolean
    /** kind: 0 accelerometer, 1 gyroscope. */
    external fun engineRawSensor(h: Long, nanos: Long, kind: Int, x: Float, y: Float, z: Float)
    external fun engineOffRoadAt(h: Long, nanos: Long): DoubleArray?
    external fun engineSlamRow(h: Long, nanos: Long): DoubleArray?
    /** known: version of the line that is already here, -1 = none. */
    external fun engineWayLine(h: Long, known: Int): FloatArray?
    external fun engineTerrain(h: Long, nanos: Long): ByteArray?
    external fun engineTiltZero(h: Long, nanos: Long): Boolean
    external fun engineWayBack(h: Long, on: Boolean)
    external fun engineNewWay(h: Long)
    external fun engineOffRoadKept(h: Long): FloatArray?

    // Chips for the neural networks, see Networks.kt
    external fun netHost(libraries: String, state: String, build: String)
    external fun netStatus(): String
    external fun netPhoneCool(cool: Boolean)
    external fun netsCareful(careful: Boolean)
    external fun netTrialNeeded(path: String): Boolean
    external fun netTrialForget(path: String)
    external fun netTrialDie()
    external fun netDrivers(): String
    external fun netTrial(path: String, threads: Int, seconds: Float, all: Boolean): String
    external fun netTogether(loads: String, threads: Int, seconds: Float): String
    external fun netResults(path: String): String

    // Demo and recorded trips
    external fun demoCreate(seed: Int): Long
    external fun tripOpen(path: String): Long
    external fun tripDuration(h: Long): Float
    external fun tripInfo(h: Long): String
    /** Pairs of time and alert kind. */
    external fun tripMoments(h: Long): FloatArray
    external fun tripExport(from: String, to: String, keepPlaces: Boolean, begin: Float, end: Float): Boolean

    // Any of the three above
    external fun sourceState(h: Long, seconds: Double, packet: DoubleArray): Boolean
    external fun sourceDestroy(h: Long)

    // 3D view; all calls on the GL thread except viewCreate and paintCount
    external fun viewCreate(assets: android.content.res.AssetManager): Long
    external fun viewInit(h: Long): Boolean
    external fun viewContextLost(h: Long)
    external fun viewDraw(h: Long, source: Long, seconds: Double, angle: Int, night: Boolean, paint: Int, detail: Int, surroundings: Boolean,
                          left: Float, top: Float, right: Float, bottom: Float, width: Int, height: Int, dt: Float)
    external fun viewDestroy(h: Long)
    external fun paintCount(): Int
}
