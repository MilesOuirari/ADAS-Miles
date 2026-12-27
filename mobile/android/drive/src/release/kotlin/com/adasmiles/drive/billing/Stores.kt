package com.adasmiles.drive.billing

import android.content.Context

/** Released apps know only the real store. */
internal fun createStore(context: Context): Store = PlayStore(context)
