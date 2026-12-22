// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context

/** One hub connection and one logger for the whole app (they keep running while Settings or a log is open). */
object App {
    private var logger: Logger? = null
    private var hub: HubClient? = null

    @Synchronized fun logger(ctx: Context, prefs: Prefs): Logger =
        logger ?: Logger(ctx.applicationContext, prefs).also { logger = it }

    @Synchronized fun hub(ctx: Context, prefs: Prefs): HubClient =
        hub ?: HubClient(ctx.applicationContext, prefs, logger(ctx, prefs)).also { hub = it }
}
