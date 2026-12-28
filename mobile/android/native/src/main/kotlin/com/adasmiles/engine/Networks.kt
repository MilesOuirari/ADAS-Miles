package com.adasmiles.engine

/** The neural networks and the chips they run on: NPU, GPU or CPU. */
object Networks {
    /** One open network. `way`: "NPU", "GPU", "CPU int8" ... */
    data class AtWork(val net: String, val way: String, val ms: Float, val perSecond: Float)

    /** How one way of running a network went. Times in milliseconds. */
    data class Trial(
        val net: String, val way: String, val chosen: Boolean, val openMs: Float, val firstMs: Float, val ms: Float,
        /** Difference to the answer of the CPU, 1 = the largest that is accepted. */
        val error: Float,
        /** Opening it once more with what the driver has compiled the first time. 0 = not done. */
        val againMs: Float,
        /** Memory it took: of the process, and of the whole phone, which other apps disturb. */
        val ownMb: Float, val phoneMb: Float,
        /** Why this way is not used; empty = it works. */
        val problem: String,
    )

    /** Call it before the first network is opened. Until then only the CPU is used. */
    fun setHost(libraries: String, state: String, build: String) = Native.netHost(libraries, state, build)

    /** Tell it every second or so during a drive: a chip that became slow by the heat may come back when the phone is cool. */
    fun phoneCool(cool: Boolean) = Native.netPhoneCool(cool)

    /** Networks that open from now on stay on the CPU, and [measured] is about the CPU. */
    fun careful(yes: Boolean) = Native.netsCareful(yes)

    fun atWork(): List<AtWork> = works(Native.netStatus())

    fun needsTrial(path: String) = Native.netTrialNeeded(path)

    /** Also forgets crashes. */
    fun forget(path: String) = Native.netTrialForget(path)

    /** Takes a while, and a broken driver may end the process: only for a process of its own. */
    fun trial(path: String, threads: Int, seconds: Float, all: Boolean) = trials(Native.netTrial(path, threads, seconds, all))

    /** Ends this process at once, whatever a driver is doing. The next [trial] goes on where this one was. */
    fun endTrial() = Native.netTrialDie()

    /** One line per fact about chip, libraries and drivers. Loads them: only for a process of its own. */
    fun drivers(): List<String> = Native.netDrivers().lines().filter { it.isNotBlank() }

    /** How often a network works during a drive; `onCpu`: it stays there, however fast other chips are. */
    data class Load(val path: String, val perSecond: Float, val onCpu: Boolean = false)

    /** All of them at the same time, each on its best chip. Also only for a process of its own. */
    fun together(loads: List<Load>, threads: Int, seconds: Float): List<AtWork> =
        works(Native.netTogether(loads.joinToString("") { "${it.path}\t${it.perSecond} ${if (it.onCpu) 1 else 0}\n" }, threads, seconds))

    /** What earlier trials found out. */
    fun results(path: String) = trials(Native.netResults(path))

    /** Milliseconds for one pass on the best chip, null if there was no trial. */
    fun measured(path: String): Float? = results(path).find { it.chosen }?.ms

    internal fun trials(table: String) = rows(table, 11) {
        Trial(it[0], it[1], it[2] == "1", it[3].toFloat(), it[4].toFloat(), it[5].toFloat(), it[6].toFloat(),
            it[7].toFloat(), it[8].toFloat(), it[9].toFloat(), it[10].trim())
    }

    private fun works(table: String) = rows(table, 4) { AtWork(it[0], it[1], it[2].toFloat(), it[3].toFloat()) }

    private fun <T> rows(table: String, fields: Int, row: (List<String>) -> T): List<T> =
        table.lines().map { it.split('\t') }.filter { it.size == fields }.map(row)
}
