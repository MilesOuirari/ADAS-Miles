package com.adasmiles.ui.settings

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.Settings
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.PairedDevice
import com.adasmiles.ui.UiDeps
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.mapLatest
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

class SettingsViewModel(private val deps: UiDeps) : ViewModel() {
    val settings: StateFlow<Settings> = deps.settings.settings

    fun change(f: (Settings) -> Settings) { viewModelScope.launch { deps.settings.update(f) } }

    /** Read again whenever the permission changes or Bluetooth is switched on. */
    @OptIn(ExperimentalCoroutinesApi::class)
    val devices: StateFlow<List<PairedDevice>> = deps.system.grants.map { it[AppPermission.BLUETOOTH] == Grant.GRANTED }
        .combine(deps.secondPhone?.bluetooth ?: flowOf(true)) { allowed, on -> allowed && on }.distinctUntilChanged()
        .mapLatest { if (it) deps.system.pairedDevices() else emptyList() }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(0), emptyList())

    /** Everything that drives left behind. The largest files go first: a full disk may have no room left to write down the rest. */
    fun deleteTrips() {
        viewModelScope.launch {
            deps.offRoad?.run { deleteAllRecordings(); newWay() }
            deps.disk.write { deps.trips.deleteAll(); deps.incidents?.deleteAll() }
        }
    }
}

/** Currencies to choose from: those of the countries around, then the big ones. The phone's own comes first. */
fun currencies(own: String?): List<String> = (listOfNotNull(own) + listOf("EUR", "CHF", "GBP", "USD", "PLN", "CZK", "DKK", "SEK", "NOK", "HUF", "TRY", "CAD", "AUD")).distinct()
