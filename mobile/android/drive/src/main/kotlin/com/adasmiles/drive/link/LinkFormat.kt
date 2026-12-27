package com.adasmiles.drive.link

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.IOException
import java.io.InputStream
import java.util.zip.CRC32

/** What two phones say to each other. */
internal sealed interface Message {
    /** Always the first word of the phone in the holder. */
    data class Hello(val version: Int, val app: String, val appVersion: String) : Message

    /**
     * [ageMs]: time since [moment] was measured. [echo] is the last [Answer] that had arrived, [heldMs] the time since
     * then. With both the receiver knows on its own clock how long this message can have been on its way at most.
     */
    data class State(val number: Int, val echo: Int, val heldMs: Int, val ageMs: Int, val moment: SharedMoment) : Message

    /** The drive is over. */
    data class End(val number: Int) : Message

    /** The receiver has got message [number]; 0 = the greeting. */
    data class Answer(val number: Int) : Message
}

/** The other app speaks another version of this format. */
internal class OtherVersion : IOException("other version")

/**
 * A message as bytes: "ML", version, type, length of the content (2 bytes), content, CRC-32 of everything before it.
 * Big endian. A number that is not known is NaN.
 *
 * This frame and the content of the greeting stay the same in all versions, so that another one is recognised for
 * certain. Everything else, also the order of the enums in the contracts, may only change together with [VERSION].
 */
internal object LinkFormat {
    const val VERSION = 1
    private const val MAGIC = 0x4D4C
    private const val LONGEST = 512
    private const val HEAD = 6
    private const val LONGEST_NAME = 60

    private const val HELLO = 1
    private const val STATE = 2
    private const val END = 3
    private const val ANSWER = 4

    private const val DEMO = 1
    private const val CALIBRATED = 2
    private const val LEAD_RELIABLE = 4
    private const val WET_ONLY = 8
    private const val MILES = 16
    private const val REST = 32
    private const val WAITING = 64

    fun bytes(m: Message): ByteArray {
        val content = ByteArrayOutputStream()
        val type = DataOutputStream(content).write(m)
        val whole = ByteArrayOutputStream()
        DataOutputStream(whole).run {
            writeShort(MAGIC)
            writeByte(if (m is Message.Hello) m.version else VERSION)
            writeByte(type)
            writeShort(content.size())
            content.writeTo(this)
            writeInt(crc(whole.toByteArray()))
        }
        return whole.toByteArray()
    }

    /**
     * Waits for the next message. Types that this version does not know are passed over.
     * @throws OtherVersion if the bytes arrived as they were sent and still make no sense here
     * @throws IOException at the end and if the bytes are damaged: the connection is of no use any more
     */
    fun read(from: InputStream): Message {
        val input = DataInputStream(from)
        while (true) {
            val head = ByteArray(HEAD).also(input::readFully)
            val h = DataInputStream(ByteArrayInputStream(head))
            if (h.readUnsignedShort() != MAGIC) throw IOException("not from this app")
            val version = h.readUnsignedByte()
            val type = h.readUnsignedByte()
            val length = h.readUnsignedShort()
            if (length > LONGEST) throw IOException("too long: $length")
            val content = ByteArray(length).also(input::readFully)
            if (input.readInt() != crc(head + content)) throw IOException("damaged")
            val c = DataInputStream(ByteArrayInputStream(content))
            if (type == HELLO) return try { Message.Hello(version, c.readUTF(), c.readUTF()) } catch (_: IOException) { throw OtherVersion() }
            if (version != VERSION) throw OtherVersion()
            try { return c.message(type) ?: continue } catch (_: IOException) { throw OtherVersion() }
        }
    }

    private fun DataOutputStream.write(m: Message): Int = when (m) {
        is Message.Hello -> { writeUTF(m.app.take(LONGEST_NAME)); writeUTF(m.appVersion.take(LONGEST_NAME)); HELLO }
        is Message.State -> {
            writeInt(m.number); writeInt(m.echo)
            writeShort(m.heldMs.coerceIn(0, 0xFFFF)); writeShort(m.ageMs.coerceIn(0, 0xFFFF))
            write(m.moment)
            STATE
        }
        is Message.End -> { writeInt(m.number); END }
        is Message.Answer -> { writeInt(m.number); ANSWER }
    }

    private fun DataInputStream.message(type: Int): Message? = when (type) {
        STATE -> Message.State(readInt(), readInt(), readUnsignedShort(), readUnsignedShort(), moment())
        END -> Message.End(readInt())
        ANSWER -> Message.Answer(readInt())
        else -> null
    }

    private fun DataOutputStream.write(m: SharedMoment) {
        val limit = m.limit
        fun flag(on: Boolean, bit: Int) = if (on) bit else 0
        writeByte(
            flag(m.demo, DEMO) + flag(m.calibrated, CALIBRATED) + flag(m.leadReliable, LEAD_RELIABLE) +
                flag((limit as? Limit.Kmh)?.wetOnly == true, WET_ONLY) + flag(m.miles, MILES) + flag(m.rest, REST) + flag(m.waiting, WAITING),
        )
        writeFloat(m.speed ?: Float.NaN)
        writeShort(when (limit) { is Limit.Kmh -> limit.value; Limit.None -> -1; Limit.Unknown -> 0 })
        writeByte(m.speedMarginKmh)
        writeByte(m.alert.kind.ordinal); writeByte(m.alert.level.ordinal); writeLong(m.alert.serial)
        writeFloat(m.headway ?: Float.NaN)
        writeByte(m.sight.ordinal); writeByte(m.sightReason.ordinal)
        writeInt(m.problems.sumOf { 1 shl it.ordinal })
    }

    private fun DataInputStream.moment(): SharedMoment {
        val flags = readUnsignedByte()
        val speed = known()
        val limit = readShort().toInt()
        val margin = readUnsignedByte()
        val alert = Alert(one(AlertKind.entries), one(AlertLevel.entries), readLong(), 0)
        val headway = known()
        val sight = one(Sight.entries)
        val reason = one(SightReason.entries)
        val problems = readInt()
        fun on(bit: Int) = flags and bit != 0
        return SharedMoment(
            on(DEMO), speed,
            when { limit > 0 -> Limit.Kmh(limit, on(WET_ONLY)); limit < 0 -> Limit.None; else -> Limit.Unknown },
            margin, on(MILES), alert, headway, on(LEAD_RELIABLE), sight, reason, on(CALIBRATED),
            Problem.entries.filterTo(mutableSetOf()) { problems and (1 shl it.ordinal) != 0 }, on(REST), on(WAITING),
        )
    }

    private fun DataInputStream.known(): Float? = readFloat().takeIf { it.isFinite() && it >= 0 }
    private fun <T> DataInputStream.one(of: List<T>): T = of.getOrNull(readUnsignedByte()) ?: throw IOException("unknown value")
    private fun crc(bytes: ByteArray): Int = CRC32().apply { update(bytes) }.value.toInt()
}
