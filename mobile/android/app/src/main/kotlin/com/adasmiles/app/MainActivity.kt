package com.adasmiles.app

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.text.BasicText
import com.adasmiles.engine.Demo

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val demo = Demo()
        setContent { BasicText("ADAS Miles ${demo.reading(1.0)}") }
    }
}
