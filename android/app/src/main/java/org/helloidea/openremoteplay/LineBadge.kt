package org.helloidea.openremoteplay

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.view.View

/** Says in a corner whether the console is at home or far away, and fades. */
class LineBadge(context: Context) : View(context) {
    private val dp = resources.displayMetrics.density
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 1.6f * dp
        strokeJoin = Paint.Join.ROUND
        color = Color.WHITE
    }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 13 * dp; color = Color.WHITE }
    private val back = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.argb(140, 0, 0, 0) }
    private val house = Path()
    private var away = false
    private var label = ""

    init {
        alpha = 0f
    }

    fun show(away: Boolean, narrow: Boolean) =
        put(away, narrow, context.getString(if (away) R.string.from_away else R.string.at_home).let {
            if (narrow) context.getString(R.string.line_lowered, it) else it
        }, 3000)

    /** Stays until the next one. */
    fun hold(away: Boolean, words: String) = put(away, false, words, 0)

    private fun put(away: Boolean, narrow: Boolean, words: String, ms: Long) {
        this.away = away
        label = words
        // Amber stands for a line that has got narrow.
        line.color = if (narrow) Color.rgb(255, 200, 90) else Color.WHITE
        contentDescription = label
        requestLayout()
        invalidate()
        animate().cancel()
        alpha = 1f
        if (ms > 0) animate().alpha(0f).setStartDelay(ms).setDuration(600).start()
    }

    fun hide() {
        animate().cancel()
        alpha = 0f
    }

    override fun onMeasure(widthSpec: Int, heightSpec: Int) =
        setMeasuredDimension((text.measureText(label) + 44 * dp).toInt(), (30 * dp).toInt())

    override fun onDraw(canvas: Canvas) {
        val r = height / 2f
        canvas.drawRoundRect(0f, 0f, width.toFloat(), height.toFloat(), r, r, back)
        val x = 18 * dp
        val s = 7 * dp
        if (away) {
            canvas.drawCircle(x, r, s, line)
            canvas.drawOval(x - s * .45f, r - s, x + s * .45f, r + s, line)
            canvas.drawLine(x - s, r, x + s, r, line)
        } else {
            house.rewind()
            house.moveTo(x - s, r)
            house.lineTo(x, r - s)
            house.lineTo(x + s, r)
            house.moveTo(x - s * .7f, r - s * .2f)
            house.lineTo(x - s * .7f, r + s * .85f)
            house.lineTo(x + s * .7f, r + s * .85f)
            house.lineTo(x + s * .7f, r - s * .2f)
            canvas.drawPath(house, line)
        }
        canvas.drawText(label, 32 * dp, r - (text.ascent() + text.descent()) / 2, text)
    }
}
