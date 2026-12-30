package org.helloidea.openremoteplay

import android.app.Activity
import android.view.KeyEvent
import android.widget.EditText

/**
 * The controller's cross presses what the focus is on. Android does that by itself for most
 * controllers but not for all, and wants a press first if the screen was touched before.
 */
fun Activity.choose(event: KeyEvent): Boolean {
    val at = currentFocus
    if (event.keyCode != KeyEvent.KEYCODE_BUTTON_A || at == null || at is EditText) return false
    if (event.action == KeyEvent.ACTION_DOWN) {
        if (event.repeatCount == 0) at.isPressed = true
    } else if (at.isPressed) {  // not when it was still held from the game
        at.isPressed = false
        if (!event.isCanceled) at.performClick()
    }
    return true
}

/** The state of a PS5 controller, numbered as in core/include/rp/session.h. */
class Pad {
    var buttons = 0
    var l2 = 0
    var r2 = 0
    /** Left x and y, right x and y, from -32767 to 32767; down is positive. */
    val sticks = IntArray(4)
    /** Two fingers on the touchpad: down and where, or -1. See [finger]. */
    val fingers = intArrayOf(-1, -1)

    fun clear() {
        buttons = 0; l2 = 0; r2 = 0
        sticks.fill(0)
        fingers.fill(-1)
    }

    companion object {
        const val CROSS = 1
        const val CIRCLE = 1 shl 1
        const val SQUARE = 1 shl 2
        const val TRIANGLE = 1 shl 3
        const val LEFT = 1 shl 4
        const val RIGHT = 1 shl 5
        const val UP = 1 shl 6
        const val DOWN = 1 shl 7
        const val L1 = 1 shl 8
        const val R1 = 1 shl 9
        const val L3 = 1 shl 10
        const val R3 = 1 shl 11
        const val OPTIONS = 1 shl 12
        const val CREATE = 1 shl 13
        const val TOUCHPAD = 1 shl 14
        const val HOME = 1 shl 15

        /** [x] and [y] go from 0 to 1 across the touchpad. */
        fun finger(x: Float, y: Float) =
            (x.coerceIn(0f, 1f) * 1919).toInt() shl 16 or (y.coerceIn(0f, 1f) * 1078).toInt()

        /** What two sources hold down together. */
        fun merge(a: Pad, b: Pad, to: Pad) {
            to.buttons = a.buttons or b.buttons
            to.l2 = maxOf(a.l2, b.l2)
            to.r2 = maxOf(a.r2, b.r2)
            for (i in 0..3) to.sticks[i] = (a.sticks[i] + b.sticks[i]).coerceIn(-32767, 32767)
            for (i in 0..1) to.fingers[i] = if (a.fingers[i] >= 0) a.fingers[i] else b.fingers[i]
        }
    }
}
