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
class LinePanel(context: Context, alwaysOn: Boolean, private val onQuality: (Quality) -> Unit, private val onAlways: (Boolean) -> Unit,
                private val onStop: () -> Unit, private val onRest: () -> Unit) :
    LinearLayout(context) {
    private val head = Look.text(context, "", 15f, bold = true)
    private val use = Look.text(context, "", 14f, Look.soft)
    private val buttons = ArrayList<TextView>()
    private val away = Runnable { hide() }
    private val always = Switch(context)
    private val rest = Look.button(context, context.getString(R.string.rest_and_stop), 14f, Look.quiet(context)) { onRest() }
    private val ends = LinearLayout(context).apply { clipChildren = false }

    /** A controller or a remote control moves around on it, instead of playing. */
    var grabbed = false
        private set
    /** When it goes, in whichever way. */
    var onGone = {}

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
            isBaselineAligned = false
            val gap = context.dp(3)
            setPadding(gap, gap, gap, gap)
        }
        for (q in qualities) {
            val b = Look.button(context, context.getString(q.name), 14f, Look.segment(context, false)) {
                onQuality(q)
                stay()
            }.apply { isFocusable = false }  // a controller's cross belongs to the game
            buttons += b
            track.addView(b, LayoutParams(0, context.dp(40), 1f))
        }
        addView(track, LayoutParams(-1, -2).apply { topMargin = context.dp(10) })
        addView(always.apply {
            text = context.getString(R.string.always_show)
            textSize = 14f
            setTextColor(Look.soft)
            isChecked = alwaysOn
            background = Look.quiet(context)
            setPadding(context.dp(10), 0, context.dp(10), 0)
            isFocusable = false
            setOnCheckedChangeListener { _, on ->
                onAlways(on)
                stay()
            }
        }, LayoutParams(-1, context.dp(40)).apply { topMargin = context.dp(6) })
        ends.addView(Look.button(context, context.getString(R.string.hide), 14f, Look.quiet(context)) { hide() }, LayoutParams(0, context.dp(40), 1f))
        ends.addView(Look.button(context, context.getString(R.string.stop_playing), 14f, Look.quiet(context)) { onStop() },
            LayoutParams(0, context.dp(40), 1f))
        addView(ends, LayoutParams(-1, -2).apply { topMargin = context.dp(4) })
        addView(rest.apply { isFocusable = false }, LayoutParams(-1, context.dp(40)).apply { topMargin = context.dp(4) })
    }

    /** [grab] when it's to be used without touching the screen. */
    fun show(kbps: Int, grab: Boolean = false) {
        grabbed = grab
        mark(kbps)
        ends.visibility = if (grab) View.VISIBLE else View.GONE
        for (b in buttons + always + rest) {
            b.isFocusable = grab
            // Or it can't have the focus before the first arrow is pressed, if the screen was touched last.
            b.isFocusableInTouchMode = grab
        }
        animate().cancel()
        alpha = 1f
        visibility = View.VISIBLE
        if (grab) (buttons.firstOrNull { it.isSelected } ?: buttons[0]).requestFocus()
        stay()
    }

    fun mark(kbps: Int) = qualities.forEachIndexed { i, q ->
        buttons[i].background = Look.segment(context, q.kbps == kbps)
        buttons[i].isSelected = q.kbps == kbps
        buttons[i].setTextColor(if (q.kbps == kbps) Look.ink else Look.soft)
    }

    /** [now] in kbit/s, or negative when it isn't known yet; [total] in kilobytes. */
    fun tell(far: Boolean, narrow: Boolean, now: Int, total: Int) {
        head.text = context.getString(R.string.line_state, context.getString(if (far) R.string.from_away else R.string.at_home),
            context.getString(if (narrow) R.string.line_busy else R.string.line_good))
        use.text = if (now < 0) context.getString(R.string.line_total, amount(total))
        else context.getString(R.string.line_use, speed(now), amount(total))
    }

    companion object {
        fun speed(kbps: Int): String = String.format(Locale.ROOT, "%.1f Mbps", kbps / 1000f)
        fun amount(kilobytes: Int): String =
            if (kilobytes < 1_000_000) "${kilobytes / 1000} MB" else String.format(Locale.ROOT, "%.2f GB", kilobytes / 1e6)
    }

    fun hide() {
        removeCallbacks(away)
        if (visibility == View.GONE) return
        grabbed = false
        visibility = View.GONE
        onGone()
    }

    fun stay() {
        removeCallbacks(away)
        if (visibility == View.VISIBLE) postDelayed(away, if (grabbed) 20000 else 6000)
    }
}
