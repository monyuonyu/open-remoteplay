package org.helloidea.openremoteplay

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot
import kotlin.math.min

/** Buttons and sticks drawn over the picture, for playing without a controller. */
@SuppressLint("ViewConstructor")
class TouchControls(context: Context, private val onHide: () -> Unit, private val onMiss: () -> Unit, private val onChange: (Pad) -> Unit) : View(context) {
    private enum class Kind { BUTTON, L2, R2, LEFT_STICK, RIGHT_STICK, TOUCHPAD, DPAD, HIDE }

    /** Places are parts of the height, from the left edge or, when [fromRight], from the right one. */
    private class Control(val kind: Kind, val label: String, val button: Int, val x: Float, val y: Float,
                          val radius: Float, val fromRight: Boolean = false, val middle: Boolean = false) {
        var cx = 0f
        var cy = 0f
        var r = 0f
        val finger = floatArrayOf(0f, 0f)  // where a stick is pushed, from -1 to 1
        var pointer = -1
    }

    private val controls = listOf(
        Control(Kind.LEFT_STICK, "", 0, .58f, .76f, .17f),
        Control(Kind.RIGHT_STICK, "", 0, .58f, .76f, .17f, fromRight = true),
        Control(Kind.DPAD, "", 0, .26f, .48f, .17f),
        Control(Kind.BUTTON, "△", Pad.TRIANGLE, .26f, .36f, .068f, true),
        Control(Kind.BUTTON, "✕", Pad.CROSS, .26f, .60f, .068f, true),
        Control(Kind.BUTTON, "□", Pad.SQUARE, .38f, .48f, .068f, true),
        Control(Kind.BUTTON, "○", Pad.CIRCLE, .14f, .48f, .068f, true),
        Control(Kind.L2, "L2", 0, .14f, .11f, .075f),
        Control(Kind.BUTTON, "L1", Pad.L1, .32f, .11f, .075f),
        Control(Kind.R2, "R2", 0, .14f, .11f, .075f, true),
        Control(Kind.BUTTON, "R1", Pad.R1, .32f, .11f, .075f, true),
        Control(Kind.BUTTON, "L3", Pad.L3, .14f, .86f, .055f),
        Control(Kind.BUTTON, "R3", Pad.R3, .14f, .86f, .055f, true),
        Control(Kind.TOUCHPAD, context.getString(R.string.touchpad), 0, 0f, .11f, .30f, middle = true),
        Control(Kind.BUTTON, "CREATE", Pad.CREATE, -.44f, .11f, .06f, middle = true),
        Control(Kind.BUTTON, "OPTIONS", Pad.OPTIONS, .44f, .11f, .06f, middle = true),
        Control(Kind.BUTTON, "PS", Pad.HOME, -.07f, .93f, .05f, middle = true),
        Control(Kind.HIDE, context.getString(R.string.hide), 0, .07f, .93f, .05f, middle = true),
    )
    private val pad = Pad()
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; color = Color.argb(120, 255, 255, 255) }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; color = Color.argb(200, 255, 255, 255) }
    private val box = RectF()
    private val arrow = Path()
    private var padTouched = 0L
    private var padPressed = false

    override fun onSizeChanged(w: Int, h: Int, oldW: Int, oldH: Int) {
        // On narrow screens everything shrinks to fit.
        val unit = min(h.toFloat(), w / 1.9f)
        for (c in controls) {
            c.cx = when {
                c.middle -> w / 2f + c.x * unit
                c.fromRight -> w - c.x * unit
                else -> c.x * unit
            }
            c.cy = if (c.y < .3f) c.y * unit else h - (1 - c.y) * unit
            c.r = c.radius * unit
        }
        line.strokeWidth = unit * .005f
    }

    override fun onDraw(canvas: Canvas) {
        for (c in controls) {
            val held = c.pointer >= 0
            fill.color = Color.argb(if (held) 110 else 45, 255, 255, 255)
            when (c.kind) {
                Kind.TOUCHPAD -> {
                    box.set(c.cx - c.r, c.cy - c.r * .3f, c.cx + c.r, c.cy + c.r * .3f)
                    canvas.drawRoundRect(box, c.r * .08f, c.r * .08f, if (padPressed) fill else line)
                }
                Kind.LEFT_STICK, Kind.RIGHT_STICK -> {
                    canvas.drawCircle(c.cx, c.cy, c.r, line)
                    canvas.drawCircle(c.cx + c.finger[0] * c.r * .6f, c.cy + c.finger[1] * c.r * .6f, c.r * .45f, fill)
                }
                Kind.DPAD -> {
                    for ((dx, dy, b) in DIRECTIONS) {
                        fill.color = Color.argb(if (held && pad.buttons and b != 0) 130 else 45, 255, 255, 255)
                        val x = c.cx + dx * c.r * .68f
                        val y = c.cy + dy * c.r * .68f
                        canvas.drawCircle(x, y, c.r * .36f, fill)
                        val a = c.r * .14f
                        arrow.rewind()
                        arrow.moveTo(x + dx * a, y + dy * a)
                        arrow.lineTo(x - dx * a * .7f - dy * a, y - dy * a * .7f - dx * a)
                        arrow.lineTo(x - dx * a * .7f + dy * a, y - dy * a * .7f + dx * a)
                        arrow.close()
                        canvas.drawPath(arrow, text)
                    }
                }
                else -> canvas.drawCircle(c.cx, c.cy, c.r, fill)
            }
            if (c.label.isEmpty()) continue
            text.textSize = when { c.kind == Kind.TOUCHPAD -> c.r * .085f; c.label.length > 4 -> c.r * .42f; c.label.length > 2 -> c.r * .7f; else -> c.r * .8f }
            canvas.drawText(c.label, c.cx, c.cy - (text.ascent() + text.descent()) / 2, text)
        }
    }

    private fun find(x: Float, y: Float): Control? = controls
        .filter { it.pointer < 0 }
        .map { c ->
            c to if (c.kind == Kind.TOUCHPAD && kotlin.math.abs(x - c.cx) < c.r && kotlin.math.abs(y - c.cy) < c.r * .34f) 0f
            else if (c.kind == Kind.TOUCHPAD) Float.MAX_VALUE
            else hypot(x - c.cx, y - c.cy) / c.r
        }
        .minByOrNull { it.second }?.takeIf { it.second < 1.35f }?.first

    @SuppressLint("ClickableViewAccessibility")  // these aren't clicks
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                val hit = find(e.getX(i), e.getY(i))
                if (hit == null) onMiss()
                hit?.let { c ->
                    c.pointer = e.getPointerId(i)
                    if (c.kind == Kind.TOUCHPAD) {
                        padPressed = e.eventTime - padTouched < 300
                        padTouched = e.eventTime
                    }
                    if (c.kind != Kind.TOUCHPAD || padPressed) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
                    move(c, e.getX(i), e.getY(i))
                    if (c.kind == Kind.HIDE) return true.also { onHide() }
                }
            }
            MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount)
                controls.firstOrNull { it.pointer == e.getPointerId(i) }?.let { move(it, e.getX(i), e.getY(i)) }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> release(e.getPointerId(e.actionIndex))
            MotionEvent.ACTION_CANCEL -> controls.forEach { if (it.pointer >= 0) release(it.pointer) }
        }
        update()
        return true
    }

    private fun move(c: Control, x: Float, y: Float) {
        val reach = if (c.kind == Kind.DPAD) c.r else c.r * .85f
        c.finger[0] = (x - c.cx) / reach
        c.finger[1] = (y - c.cy) / reach
        val length = hypot(c.finger[0], c.finger[1])
        if (length > 1 && c.kind != Kind.TOUCHPAD) {
            c.finger[0] /= length
            c.finger[1] /= length
        }
    }

    private fun release(pointer: Int) {
        val c = controls.firstOrNull { it.pointer == pointer } ?: return
        c.pointer = -1
        c.finger.fill(0f)
        if (c.kind == Kind.TOUCHPAD) padPressed = false
    }

    private fun update() {
        pad.clear()
        for (c in controls) {
            if (c.pointer < 0) continue
            val (x, y) = c.finger
            when (c.kind) {
                Kind.BUTTON -> pad.buttons = pad.buttons or c.button
                Kind.L2 -> pad.l2 = 255
                Kind.R2 -> pad.r2 = 255
                Kind.LEFT_STICK, Kind.RIGHT_STICK -> {
                    val at = if (c.kind == Kind.LEFT_STICK) 0 else 2
                    pad.sticks[at] = (x * 32767).toInt()
                    pad.sticks[at + 1] = (y * 32767).toInt()
                }
                Kind.DPAD -> for ((dx, dy, b) in DIRECTIONS) if (x * dx + y * dy > .38f) pad.buttons = pad.buttons or b
                Kind.HIDE -> Unit
                Kind.TOUCHPAD -> {
                    pad.fingers[0] = Pad.finger((x * .85f + 1) / 2, (y * .85f / .3f + 1) / 2)
                    if (padPressed) pad.buttons = pad.buttons or Pad.TOUCHPAD
                }
            }
        }
        invalidate()
        onChange(pad)
    }

    /** Lets go of everything, as when a controller takes over. */
    fun reset() {
        controls.forEach { if (it.pointer >= 0) release(it.pointer) }
        update()
    }

    private companion object {
        val DIRECTIONS = listOf(Triple(-1, 0, Pad.LEFT), Triple(1, 0, Pad.RIGHT), Triple(0, -1, Pad.UP), Triple(0, 1, Pad.DOWN))
    }
}
