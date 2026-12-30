package org.helloidea.openremoteplay

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.view.Gravity
import android.view.View
import android.widget.LinearLayout
import android.widget.Switch
import android.widget.TextView
import java.util.Locale
import org.helloidea.openremoteplay.Look.dp

/** Shown for a while after a touch: what the connection is like and takes, and the qualities to change to. */
@SuppressLint("ViewConstructor")
class LinePanel(context: Context, always: Boolean, private val onQuality: (Quality) -> Unit, private val onAlways: (Boolean) -> Unit) :
    LinearLayout(context) {
    private val head = Look.text(context, "", 15f, bold = true)
    private val use = Look.text(context, "", 14f, Look.soft)
    private val buttons = ArrayList<TextView>()
    private val away = Runnable { hide() }

    init {
        orientation = VERTICAL
        background = GradientDrawable().apply {
            cornerRadius = context.dp(24).toFloat()
            setColor(Color.argb(200, 12, 16, 34))
            setStroke(context.dp(1), Color.argb(40, 255, 255, 255))
        }
        val pad = context.dp(14)
        setPadding(pad, pad, pad, pad)
        isClickable = true  // a touch beside a button isn't one for the game
        visibility = View.GONE
        val top = LinearLayout(context).apply { gravity = Gravity.CENTER_VERTICAL }
        top.addView(head, LayoutParams(0, -2, 1f))
        top.addView(use)
        addView(top, LayoutParams(-1, -2))
        val track = LinearLayout(context).apply {
            background = Look.track(context)
            val gap = context.dp(3)
            setPadding(gap, gap, gap, gap)
        }
        for (q in qualities) {
            val b = Look.button(context, q.name, 14f, Look.segment(context, false)) {
                onQuality(q)
                stay()
            }.apply { isFocusable = false }  // a controller's cross belongs to the game
            buttons += b
            track.addView(b, LayoutParams(0, context.dp(40), 1f))
        }
        addView(track, LayoutParams(-1, -2).apply { topMargin = context.dp(10) })
        addView(Switch(context).apply {
            text = "通信量をいつも小さく出す"
            textSize = 14f
            setTextColor(Look.soft)
            isChecked = always
            isFocusable = false
            setOnCheckedChangeListener { _, on ->
                onAlways(on)
                stay()
            }
        }, LayoutParams(-1, context.dp(40)).apply { topMargin = context.dp(6) })
    }

    fun show(kbps: Int) {
        mark(kbps)
        animate().cancel()
        alpha = 1f
        visibility = View.VISIBLE
        stay()
    }

    fun mark(kbps: Int) = qualities.forEachIndexed { i, q ->
        buttons[i].background = Look.segment(context, q.kbps == kbps)
        buttons[i].setTextColor(if (q.kbps == kbps) Look.ink else Look.soft)
    }

    /** [now] in kbit/s, or negative when it isn't known yet; [total] in kilobytes. */
    fun tell(far: Boolean, narrow: Boolean, now: Int, total: Int) {
        head.text = (if (far) "外から" else "家の中") + if (narrow) "・混んでいます" else "・良好"
        use.text = (if (now < 0) "" else "${speed(now)} ・ ") + "今回 ${amount(total)}"
    }

    companion object {
        fun speed(kbps: Int): String = String.format(Locale.ROOT, "%.1f Mbps", kbps / 1000f)
        fun amount(kilobytes: Int): String =
            if (kilobytes < 1_000_000) "${kilobytes / 1000} MB" else String.format(Locale.ROOT, "%.2f GB", kilobytes / 1e6)
    }

    fun hide() {
        removeCallbacks(away)
        visibility = View.GONE
    }

    private fun stay() {
        removeCallbacks(away)
        postDelayed(away, 6000)
    }
}
