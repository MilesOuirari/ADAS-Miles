package com.adasmiles.ui.design

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.addPathNodes
import androidx.compose.ui.unit.dp

/** One set of line icons on a grid of 24 with the same stroke. Filled parts are used only where a line would be too thin. */
object Icons {
    private fun icon(name: String, line: String = "", fill: String = "", mirrored: Boolean = false, stroke: Float = 1.8f): ImageVector =
        ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f, autoMirror = mirrored).apply {
            if (line.isNotEmpty()) addPath(
                addPathNodes(line), stroke = SolidColor(Color.Black), strokeLineWidth = stroke,
                strokeLineCap = StrokeCap.Round, strokeLineJoin = StrokeJoin.Round,
            )
            if (fill.isNotEmpty()) addPath(addPathNodes(fill), fill = SolidColor(Color.Black), pathFillType = PathFillType.EvenOdd)
        }.build()

    private fun dot(x: Double, y: Double, r: Double) = "M${x - r},${y}a$r,$r 0 1,0 ${2 * r},0a$r,$r 0 1,0 ${-2 * r},0z"

    // Places in the app
    /** Road running to the horizon. */
    val road = icon("road", "M8.5,4L4,20M15.5,4L20,20M12,4.5v2.5M12,10.5v3M12,17v3.5")
    val route = icon("route", "M6.2,17.6C6.2,12 17.8,14 17.8,6.8" + dot(6.2, 19.6, 2.0) + dot(17.8, 4.6, 2.0))
    val car = icon(
        "car", "M4,16.5v-4l2-5.2A2,2 0 0,1 7.9,6h8.2a2,2 0 0,1 1.9,1.3l2,5.2v4a1,1 0 0,1 -1,1H5a1,1 0 0,1 -1,-1zM4.6,11.5h14.8M5.8,17.5v1.7M18.2,17.5v1.7",
        dot(7.6, 14.5, 1.1) + dot(16.4, 14.5, 1.1),
    )
    val sliders = icon("sliders", "M4,7h8.5M17.5,7H20M4,17h2.5M11.5,17H20" + dot(15.0, 7.0, 2.4) + dot(9.0, 17.0, 2.4))

    // Actions
    val wheel = icon("wheel", dot(12.0, 12.0, 8.5) + dot(12.0, 12.0, 2.3) + "M3.8,10.6l6,0.6M20.2,10.6l-6,0.6M12,14.3v6")
    val pin = icon("pin", "M12,21c-4,-4.4 -6.5,-7.6 -6.5,-11a6.5,6.5 0 0,1 13,0c0,3.4 -2.5,6.6 -6.5,11z" + dot(12.0, 10.0, 2.3))
    val view = icon("view", "M12,3.5l7.5,4.2v8.6L12,20.5l-7.5,-4.2V7.7zM4.7,7.9L12,12l7.3,-4.1M12,12v8.3")
    val headUp = icon("headup", "M3.5,14.5C5,8 8,5 12,5s7,3 8.5,9.5M3,19h18M9.5,14.5h5M12,10v0.01")
    val record = icon("record", "M3.5,8a2,2 0 0,1 2,-2h8a2,2 0 0,1 2,2v8a2,2 0 0,1 -2,2h-8a2,2 0 0,1 -2,-2zM15.5,11l5,-3v8l-5,-3", dot(9.5, 12.0, 1.9))
    val stop = icon("stop", fill = "M8,6.5h8a1.5,1.5 0 0,1 1.5,1.5v8a1.5,1.5 0 0,1 -1.5,1.5h-8a1.5,1.5 0 0,1 -1.5,-1.5v-8a1.5,1.5 0 0,1 1.5,-1.5z")
    val play = icon("play", fill = "M8,5.6v12.8a0.8,0.8 0 0,0 1.2,0.7l10.4,-6.4a0.8,0.8 0 0,0 0,-1.4L9.2,4.9A0.8,0.8 0 0,0 8,5.6z")
    val pause = icon("pause", "M8.5,6v12M15.5,6v12", stroke = 3.2f)
    val share = icon("share", "M12,15V4M8,7.5L12,3.5l4,4M6,11.5v7a1.5,1.5 0 0,0 1.5,1.5h9a1.5,1.5 0 0,0 1.5,-1.5v-7")
    val trash = icon("trash", "M4.5,7h15M9.5,7V4.5h5V7M6.5,7l0.8,12a1.5,1.5 0 0,0 1.5,1.4h6.4a1.5,1.5 0 0,0 1.5,-1.4l0.8,-12M10.3,11v5.5M13.7,11v5.5")
    val pencil = icon("pencil", "M4.5,19.5l1,-4.2L16.2,4.6a1.6,1.6 0 0,1 2.3,0l0.9,0.9a1.6,1.6 0 0,1 0,2.3L8.7,18.5zM14.2,6.6l3.2,3.2")
    val search = icon("search", dot(10.5, 10.5, 6.0) + "M15,15l5,5")
    val plus = icon("plus", "M12,5v14M5,12h14")
    val close = icon("close", "M6,6l12,12M18,6L6,18")
    val check = icon("check", "M5,12.5l4.8,4.8L19.5,7.2", stroke = 2.2f)
    val back = icon("back", "M19.5,12H5M11,5.5L4.5,12l6.5,6.5", mirrored = true)
    val next = icon("next", "M9.5,5.5L16,12l-6.5,6.5", mirrored = true)
    val down = icon("down", "M5.5,9.5L12,16l6.5,-6.5")
    val file = icon("file", "M7,3.5h7l4.5,4.5v11a1.5,1.5 0 0,1 -1.5,1.5H7a1.5,1.5 0 0,1 -1.5,-1.5V5A1.5,1.5 0 0,1 7,3.5zM13.7,3.8V8.3h4.5M9,13h6M9,16.5h4")
    val replay = icon("replay", "M4.5,12a7.5,7.5 0 1,0 2.4,-5.5M4.3,4.2v3.6h3.7", "M10.4,9v6a0.4,0.4 0 0,0 0.6,0.35l4.7,-3a0.4,0.4 0 0,0 0,-0.7l-4.7,-3a0.4,0.4 0 0,0 -0.6,0.35z")

    // Things
    val camera = icon("camera", "M4,8.5A1.5,1.5 0 0,1 5.5,7h2.3l1.4,-2.2h5.6L16.2,7h2.3A1.5,1.5 0 0,1 20,8.5v9a1.5,1.5 0 0,1 -1.5,1.5h-13A1.5,1.5 0 0,1 4,17.5z" + dot(12.0, 12.8, 3.3))
    val satellite = icon("satellite", dot(12.0, 12.0, 6.5) + "M12,2.8v2.7M12,18.5v2.7M2.8,12h2.7M18.5,12h2.7", dot(12.0, 12.0, 2.2))
    val bell = icon("bell", "M6.5,16.5V11a5.5,5.5 0 0,1 11,0v5.5l1.5,1.5H5zM10,20.5h4M12,5.5V3.5")
    val speakerLow = icon("speakerLow", "M4,9.5h3.5L12.5,5v14L7.5,14.5H4zM16.2,9.6l4.8,4.8M21,9.6l-4.8,4.8")
    val bluetooth = icon("bluetooth", "M7,8l10,8.2L12,20.5V3.5l5,4.3L7,16")
    val fuel = icon("fuel", "M5,20V5.5A1.5,1.5 0 0,1 6.5,4h6A1.5,1.5 0 0,1 14,5.5V20M3.5,20h12M7.5,7.5h4v3.5h-4zM14,12h1.5a1.5,1.5 0 0,1 1.5,1.5v3a1.6,1.6 0 0,0 3.2,0V9.5L17.5,6.5")
    val plug = icon("plug", "M13.2,3L6,13.2h5.2L10.2,21L18,10.4h-5.4z")
    val clock = icon("clock", dot(12.0, 12.0, 8.3) + "M12,7.2V12l3.2,2")
    val calendar = icon("calendar", "M5.5,5.5h13A1.5,1.5 0 0,1 20,7v11.5a1.5,1.5 0 0,1 -1.5,1.5h-13A1.5,1.5 0 0,1 4,18.5V7a1.5,1.5 0 0,1 1.5,-1.5zM4,10h16M8.3,3.5v3.5M15.7,3.5v3.5")
    val warning = icon("warning", "M12,4L21,19.5H3zM12,10v4.2M12,16.9v0.01", stroke = 2f)
    val info = icon("info", dot(12.0, 12.0, 8.3) + "M12,11.3v4.7M12,8v0.01", stroke = 2f)
    val lock = icon("lock", "M6,11h12v8.5H6zM8.5,11V8a3.5,3.5 0 0,1 7,0v3M12,14.3v2")
    val shield = icon("shield", "M12,3.5l7,2.5v5.5c0,4.3 -2.8,7.4 -7,9c-4.2,-1.6 -7,-4.7 -7,-9V6zM8.8,12l2.3,2.3l4.2,-4.6")
    val heat = icon("heat", "M10,14.2V5.8a2,2 0 0,1 4,0v8.4a4,4 0 1,1 -4,0zM17,6h2.5M17,9.5h2.5", dot(12.0, 17.4, 1.9))
    val storage = icon("storage", "M5,4.5h14v5.5H5zM5,14h14v5.5H5zM8,7.2v0.01M8,16.7v0.01", stroke = 2f)
    val rain = icon("rain", "M7,14.5a3.7,3.7 0 0,1 0.3,-7.3a5,5 0 0,1 9.6,1.3a3,3 0 0,1 0.1,6M8.5,17.5l-1,2.7M12.5,17.5l-1,2.7M16.5,17.5l-1,2.7")
    val book = icon("book", "M6.5,4h12v13h-12a1.8,1.8 0 0,0 0,3.5h12V17M6.5,4a1.8,1.8 0 0,0 -1.8,1.8v13M9,8h6M9,11.2h4")
    val learner = icon("learner", "M12,4.5l9.5,4.7L12,13.9L2.5,9.2zM6.5,11.5v4.8c1.6,1.5 3.4,2.2 5.5,2.2s3.9,-0.7 5.5,-2.2v-4.8M21.5,9.2v5")
    val phone = icon("phone", "M8.5,3h7A1.5,1.5 0 0,1 17,4.5v15a1.5,1.5 0 0,1 -1.5,1.5h-7A1.5,1.5 0 0,1 7,19.5v-15A1.5,1.5 0 0,1 8.5,3zM11,18h2")
    val sun = icon("sun", dot(12.0, 12.0, 4.0) + "M12,3v2M12,19v2M3,12h2M19,12h2M5.6,5.6L7,7M17,17l1.4,1.4M18.4,5.6L17,7M7,17l-1.4,1.4")
    val key = icon("key", dot(8.0, 14.5, 4.0) + "M11,11.8L19.5,4M16,7.2l2.7,2.7M13.5,9.5l1.7,1.7")
    val suitcase = icon("suitcase", "M4,8h16v11.5H4zM9,8V5h6v3M4,13h16")
    val home = icon("home", "M4.5,11L12,4.5l7.5,6.5M6.5,9.5v10h11v-10M10.3,19.3v-5h3.4v5")
    val work = icon("work", "M5,20V5h8.5v15M13.5,10H19v10M3.5,20h17M8,8.5h2.5M8,12h2.5M8,15.5h2.5M16.2,13.5v0.01M16.2,16.5v0.01")

    // Off-road
    val mountains = icon("mountains", "M2.5,18.5L8.8,7L15,18.5zM12.2,13.2L15.6,8.3L21.5,18.5H15")
    /** An angle on level ground. */
    val tilt = icon("tilt", "M20.5,18.5h-17L18,8M13,18.5a9.5,9.5 0 0,0 -1.8,-5.6")
    /** Spirit level. */
    val level = icon("level", "M4,8h16a1.2,1.2 0 0,1 1.2,1.2v5.6a1.2,1.2 0 0,1 -1.2,1.2H4a1.2,1.2 0 0,1 -1.2,-1.2V9.2A1.2,1.2 0 0,1 4,8zM8.6,8v8M15.4,8v8", dot(12.0, 12.0, 1.9))
    val compass = icon("compass", dot(12.0, 12.0, 8.5) + "M15.8,8.2l-2.2,5.4l-5.4,2.2l2.2,-5.4z")
    val wayBack = icon("wayback", "M7.5,20V9.5a4.7,4.7 0 0,1 9.4,0v7.3M12.9,13l4,4l4,-4", stroke = 2f)
    val flag = icon("flag", "M6,20.5V4M6,4.8h11.5l-2.6,3.8l2.6,3.8H6")
    val bendLeft = icon("bendleft", "M17.5,20v-7.5a3.5,3.5 0 0,0 -3.5,-3.5H5.5M9.7,4.8L5.3,9l4.4,4.2", stroke = 2.2f)
    val bendRight = icon("bendright", "M6.5,20v-7.5a3.5,3.5 0 0,1 3.5,-3.5h8.5M14.3,4.8L18.7,9l-4.4,4.2", stroke = 2.2f)

    // After an accident
    /** Lifebuoy. */
    val help = icon("help", dot(12.0, 12.0, 8.5) + dot(12.0, 12.0, 3.4) + "M6,6l3.5,3.5M18,6l-3.5,3.5M6,18l3.5,-3.5M18,18l-3.5,-3.5")
    val call = icon("call", "M8.4,4H5.6A1.6,1.6 0 0,0 4,5.7C4.6,13.3 10.7,19.4 18.3,20a1.6,1.6 0 0,0 1.7,-1.6v-2.8l-4.2,-1.4l-1.9,1.9a12,12 0 0,1 -6,-6l1.9,-1.9z")
    /** The sign on the switch of the hazard lights. */
    val hazard = icon("hazard", "M12,3.8L21,19.5H3zM12,10l3.6,6.2H8.4z")
    val triangle = icon("triangle", "M12,3.5L19.5,16.5H4.5zM12,8.2l3.4,5.9H8.6zM7,16.5L5.5,20.5M17,16.5l1.5,4")
    val vest = icon("vest", "M8.5,3.5L5,5.5V20h14V5.5L15.5,3.5L12,9.5zM12,9.5V20M5,12.7h14M5,16.2h14")
    val glass = icon("glass", "M7.5,3.5h9l-0.6,5.8a3.9,3.9 0 0,1 -7.8,0zM12,13.2V20M8.5,20h7M7.8,7.5h8.4")
    val heart = icon("heart", "M12,20C5.2,15.2 3.5,11.8 3.5,8.9A4.4,4.4 0 0,1 12,7.2A4.4,4.4 0 0,1 20.5,8.9C20.5,11.8 18.8,15.2 12,20zM6.5,12.5h3l1.5,-2.8l2,4.6l1.2,-1.8h3.3", stroke = 1.6f)
    val people = icon("people", dot(8.5, 8.0, 3.0) + "M3,19.5v-1.5a5.5,5.5 0 0,1 11,0v1.5M15,5.3a3,3 0 0,1 0,5.4M16.6,13.2a5.5,5.5 0 0,1 4.4,4.8v1.5")
    val deer = icon("deer", "M12,11.5C8.8,11.5 7,9.5 7,6.5V3.5M7,7H4V4M12,11.5c3.2,0 5,-2 5,-5v-3M17,7h3V4M9,11.8c0,4.5 1.2,8.7 3,8.7s3,-4.2 3,-8.7M9,13.2l-3.8,-0.7M15,13.2l3.8,-0.7")
    val plate = icon("plate", "M4.5,7.5h15A1.5,1.5 0 0,1 21,9v6a1.5,1.5 0 0,1 -1.5,1.5h-15A1.5,1.5 0 0,1 3,15V9a1.5,1.5 0 0,1 1.5,-1.5zM6.8,7.5v9M10,12h2.5M15,12h3")
    val sign = icon("sign", dot(12.0, 8.5, 5.2) + "M12,13.7V21M9.3,8.5h5.4")

    // Warnings: filled shapes that can be read at a glance
    private const val REAR = "M5.2,13.6L6.7,9.4A1.7,1.7 0 0,1 8.3,8.3h7.4a1.7,1.7 0 0,1 1.6,1.1l1.5,4.2a1.6,1.6 0 0,1 0.7,1.3v4.3a1,1 0 0,1 -1,1h-1.1a1,1 0 0,1 -1,-1v-0.7H7.6v0.7a1,1 0 0,1 -1,1H5.5a1,1 0 0,1 -1,-1v-4.3a1.6,1.6 0 0,1 0.7,-1.3z" +
        "M7.5,13h9l-1,-2.8H8.5zM7.4,17.1a1.05,1.05 0 1,0 0,-2.1a1.05,1.05 0 0,0 0,2.1zM16.6,17.1a1.05,1.05 0 1,0 0,-2.1a1.05,1.05 0 0,0 0,2.1z"

    /** Vehicle ahead with sparks: it comes closer quickly. */
    val closingIn = icon("closing", "M12,5.4V2.6M7.8,6L6.2,3.6M16.2,6l1.6,-2.4", REAR, stroke = 1.9f)
    /** Vehicle ahead with a short gap below it. */
    val tooClose = icon("close", "M7,5.2h10M7,5.2l2,-1.9M7,5.2l2,1.9M17,5.2l-2,-1.9M17,5.2l-2,1.9", REAR, stroke = 1.7f)
    val vehicle = icon("vehicle", fill = REAR)
    val person = icon(
        "person", "M12.2,8.6l-1,5.4l3.2,2.6l1.2,4.4M11.2,14l-1.3,3.6L7.2,21M12.4,9l-3.6,1.6l-1,3.4M12.6,9.2l2.3,2.7l3,0.9",
        dot(13.2, 4.6, 2.0), stroke = 2.2f,
    )
    val lane = icon("lane", "M6.5,20L9,4M17.5,20L16.9,16.2M16.4,13l-0.6,-3.8M15.4,6.5L15,4M12.5,19c0.5,-3.5 -1,-5 1.8,-9M11.7,11.6l2.7,-1.8l1.2,3", stroke = 2f)
    val moved = icon("moved", "M8.3,6.5L12,2.9l3.7,3.6", REAR, stroke = 1.9f)
    val eyeLimited = icon("eye", "M2.8,12S6,6 12,6s9.2,6 9.2,6S18,18 12,18S2.8,12 2.8,12zM4.5,20L19.5,4" + dot(12.0, 12.0, 2.6))
}
