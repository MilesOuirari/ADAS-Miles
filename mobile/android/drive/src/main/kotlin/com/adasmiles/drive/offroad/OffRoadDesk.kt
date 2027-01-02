package com.adasmiles.drive.offroad

import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.OffRoadControl
import com.adasmiles.contracts.OffRoadRecording
import com.adasmiles.contracts.WayPicture
import kotlinx.coroutines.flow.Flow

/** What the screen asks for: of the drive that runs, and of the recordings and the old way at any time. */
internal class OffRoadDesk(private val store: RecordingStore, private val file: WayFile, private val drive: () -> OffRoadSession?) : OffRoadControl {
    override fun zeroTilt() = drive()?.zeroTilt() == true
    override fun zeroFits() { drive()?.zeroFits() }
    override fun goBack(on: Boolean) { drive()?.goBack(on) }
    override fun newWay() { drive()?.newWay() ?: file.forget() }
    override fun record(on: Boolean) { drive()?.record(on) }
    override fun way(): WayPicture? = drive()?.way()
    override fun ground(): GroundPicture? = drive()?.ground()
    override val recordings: Flow<List<OffRoadRecording>> get() = store.all
    override suspend fun deleteRecording(id: String) = store.delete(id)
    override suspend fun deleteAllRecordings() = store.deleteAll()
    override suspend fun shareRecording(id: String) = store.share(id)
}
