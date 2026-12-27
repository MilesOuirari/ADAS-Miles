package com.adasmiles.drive.camera

import com.adasmiles.contracts.Problem

/**
 * Decides what to tell the driver and when to try again if the camera is taken away
 * or fails. CameraX reopens a camera that another app gave back; it gives up after real
 * errors and never notices a camera that silently stopped delivering.
 */
internal class CameraWatch {
    var problem: Problem? = null
        private set
    private var retryAt = Double.MAX_VALUE
    private var wait = FIRST_RETRY_S
    private var lastPicture = 0.0
    private var busy = false

    fun opened(seconds: Double) { lastPicture = seconds; retryAt = Double.MAX_VALUE }

    fun picture(seconds: Double) {
        lastPicture = seconds
        problem = null
        busy = false
        wait = FIRST_RETRY_S
        retryAt = Double.MAX_VALUE
    }

    /** Another app has the camera; it comes back by itself. */
    fun taken() { problem = Problem.CAMERA_BUSY; busy = true }

    fun failed(seconds: Double) {
        if (retryAt != Double.MAX_VALUE) return
        if (problem != Problem.CAMERA_BUSY) problem = Problem.CAMERA_FAILED
        retryAt = seconds + wait
        wait = (wait * 2).coerceAtMost(LONGEST_RETRY_S)
    }

    /** Call about once per second. True = close the camera and open it again now. */
    fun retry(seconds: Double): Boolean {
        if (retryAt == Double.MAX_VALUE && seconds - lastPicture > if (busy) BUSY_SILENCE_S else SILENCE_S) failed(seconds)
        if (seconds < retryAt) return false
        retryAt = Double.MAX_VALUE
        lastPicture = seconds
        return true
    }

    private companion object {
        const val FIRST_RETRY_S = 2.0
        const val LONGEST_RETRY_S = 30.0
        const val SILENCE_S = 4.0
        /** While another app films there is nothing to repair, only to look from time to time. */
        const val BUSY_SILENCE_S = 20.0
    }
}
