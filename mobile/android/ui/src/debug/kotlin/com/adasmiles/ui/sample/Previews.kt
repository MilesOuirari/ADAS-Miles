package com.adasmiles.ui.sample

import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.tooling.preview.Preview
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Settings
import com.adasmiles.ui.AdasMilesApp
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.WindowInfo

private const val NIGHT = 0x21

@Preview(name = "Portrait", widthDp = 393, heightDp = 852, locale = "de", uiMode = NIGHT)
@Preview(name = "Landscape", widthDp = 852, heightDp = 393, locale = "de", uiMode = NIGHT)
@Preview(name = "Day", widthDp = 393, heightDp = 852, locale = "en")
private annotation class Phones

@Phones @Composable
private fun First() = App(FakeApp(settings = Settings(), grants = AppPermission.entries.associateWith { Grant.ASKABLE }))

@Phones @Composable
private fun Home() = App(FakeApp())

@Phones @Composable
private fun HomeFree() = App(FakeApp(pro = ProStatus(ProKind.FREE)))

@Phones @Composable
private fun Driving() = App(FakeApp(Samples.driving))

@Phones @Composable
private fun Brake() = App(FakeApp(Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL)))

@Preview(widthDp = 240, heightDp = 135) @Composable
private fun SmallWindow() = App(FakeApp(Samples.driving), WindowInfo(pictureInPicture = true))

@Preview(name = "Tablet", widthDp = 1280, heightDp = 800, locale = "de", uiMode = NIGHT) @Composable
private fun Tablet() = App(FakeApp(DriveState()))

@Composable
private fun App(app: FakeApp, window: WindowInfo = WindowInfo()) = AdasMilesApp(remember { app }.deps, window)
