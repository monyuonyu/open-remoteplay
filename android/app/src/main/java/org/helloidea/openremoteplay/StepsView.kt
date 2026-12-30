package org.helloidea.openremoteplay

import android.animation.ValueAnimator
import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.view.Gravity
import android.view.View
import android.view.animation.LinearInterpolator
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.LinearLayout.LayoutParams as Row
import android.widget.LinearLayout.VERTICAL
import android.widget.ScrollView
import android.widget.TextView
import org.helloidea.openremoteplay.Look.dp

/** What has to happen before there's a picture: what's done, what's going on and what's still to come. */
@SuppressLint("ViewConstructor")
class StepsView(context: Context, private val onAgain: () -> Unit, private val onBack: () -> Unit) : FrameLayout(context) {
    private enum class State { WAITING, NOW, DONE, SKIPPED, FAILED }

    private class Mark(context: Context) : View(context) {
        var state = State.WAITING
            set(value) {
                field = value
                if (value == State.NOW) turn.start() else turn.cancel()
                invalidate()
            }
        private val dp = resources.displayMetrics.density
        private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 2.4f * dp
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
        private val shape = Path()
        private var angle = 0f
        private val turn = ValueAnimator.ofFloat(0f, 360f).apply {
            duration = 900
            repeatCount = ValueAnimator.INFINITE
            interpolator = LinearInterpolator()
            addUpdateListener { angle = it.animatedValue as Float; invalidate() }
        }

        override fun onDetachedFromWindow() {
            super.onDetachedFromWindow()
            turn.cancel()
        }

        override fun onDraw(canvas: Canvas) {
            val c = width / 2f
            val r = c - 2 * dp
            fun stroke(vararg at: Float) {
                shape.rewind()
                shape.moveTo(c + at[0] * r, c + at[1] * r)
                for (i in 2 until at.size step 2) shape.lineTo(c + at[i] * r, c + at[i + 1] * r)
                canvas.drawPath(shape, line)
            }
            fun disc(colour: Int) {
                fill.color = colour
                canvas.drawCircle(c, c, r, fill)
                line.color = Color.rgb(12, 16, 34)
            }
            when (state) {
                State.WAITING -> {
                    line.color = Color.argb(70, 255, 255, 255)
                    canvas.drawCircle(c, c, r, line)
                }
                State.NOW -> {
                    line.color = Color.argb(50, 255, 255, 255)
                    canvas.drawCircle(c, c, r, line)
                    line.color = Color.rgb(122, 150, 255)
                    canvas.drawArc(c - r, c - r, c + r, c + r, angle, 100f, false, line)
                }
                State.DONE -> {
                    disc(Look.good)
                    stroke(-.42f, .02f, -.1f, .34f, .44f, -.32f)
                }
                State.SKIPPED -> {
                    disc(Look.missing)
                    stroke(-.4f, 0f, .4f, 0f)
                }
                State.FAILED -> {
                    disc(Color.rgb(255, 112, 112))
                    stroke(-.34f, -.34f, .34f, .34f)
                    stroke(.34f, -.34f, -.34f, .34f)
                }
            }
        }
    }

    private fun dp(v: Int) = context.dp(v)
    private val title = Look.text(context, "", 22f, bold = true)
    private val list = LinearLayout(context).apply { orientation = VERTICAL }
    private val trouble = Look.text(context, "", 15f).apply { setLineSpacing(0f, 1.2f) }
    private val buttons = LinearLayout(context).apply { clipChildren = false }
    private val again = Look.button(context, context.getString(R.string.again), 16f, Look.primary(context)) { onAgain() }
    private val leave = Look.button(context, context.getString(R.string.back), 15f, Look.quiet(context)) { onBack() }.apply { isFocusable = false }
    private val card = LinearLayout(context)
    private val side = LinearLayout(context)
    private val marks = ArrayList<Mark>()
    private val names = ArrayList<TextView>()
    private var now = -1

    /** Out of sight until something goes wrong, as when only the quality changes. */
    var quiet = false

    init {
        background = Look.Backdrop()
        isClickable = true  // the game's controls below aren't for now
        val way = LinearLayout(context).apply { orientation = VERTICAL }
        way.addView(title)
        way.addView(list, Row(-1, -2).apply { topMargin = dp(12) })
        side.orientation = VERTICAL
        side.visibility = GONE
        side.clipChildren = false
        trouble.accessibilityLiveRegion = ACCESSIBILITY_LIVE_REGION_POLITE
        side.addView(trouble, Row(-1, -2))
        buttons.addView(again, Row(0, dp(48), 1f))
        buttons.addView(Look.button(context, context.getString(R.string.back), 16f, Look.quiet(context)) { onBack() },
            Row(0, dp(48), 1f).apply { marginStart = dp(12) })
        side.addView(buttons, Row(-1, -2).apply { topMargin = dp(16) })
        card.apply {
            background = Look.card(context)
            setPadding(dp(30), dp(22), dp(30), dp(22))
            gravity = Gravity.CENTER_VERTICAL
            clipChildren = false
            clipToPadding = false
            addView(way)
            addView(side)
        }
        val middle = LinearLayout(context).apply {
            gravity = Gravity.CENTER
            clipChildren = false
            addView(card)
        }
        addView(ScrollView(context).apply {
            isFillViewport = true
            isVerticalScrollBarEnabled = false
            addView(middle)
        }, FrameLayout.LayoutParams(-1, -1))
        addView(leave, FrameLayout.LayoutParams(dp(96), dp(44), Gravity.TOP or Gravity.START).apply { setMargins(dp(12), dp(10), 0, 0) })
        arrange()
    }

    /** What went wrong goes beside the steps: a phone on its side is too low to have it below them. */
    private fun arrange() {
        val stuck = side.visibility == VISIBLE
        val room = (if (width > 0) width else resources.displayMetrics.widthPixels) - dp(24)
        val beside = stuck && room >= dp(560)
        card.orientation = if (beside) LinearLayout.HORIZONTAL else VERTICAL
        card.layoutParams = Row(minOf(room, dp(if (beside) 760 else 430)), -2)
        card.getChildAt(0).layoutParams = if (beside) Row(0, -2, 1f) else Row(-1, -2)
        side.layoutParams = if (beside) Row(0, -2, 1.1f).apply { marginStart = dp(26) }
        else Row(-1, -2).apply { topMargin = dp(10) }
    }

    override fun onSizeChanged(w: Int, h: Int, oldW: Int, oldH: Int) {
        super.onSizeChanged(w, h, oldW, oldH)
        if (w != oldW) post(::arrange)
    }

    fun begin(heading: String, steps: List<String>) {
        title.text = heading
        side.visibility = GONE
        leave.visibility = VISIBLE
        arrange()
        list.removeAllViews()
        marks.clear()
        names.clear()
        now = -1
        steps.forEach(::add)
        visibility = if (quiet) GONE else VISIBLE
        go(0)
    }

    private fun add(name: String) {
        val mark = Mark(context)
        val text = Look.text(context, name, 16f, Look.soft)
        val row = LinearLayout(context).apply { gravity = Gravity.CENTER_VERTICAL }
        row.addView(mark, Row(dp(24), dp(24)))
        row.addView(text, Row(0, -2, 1f).apply { marginStart = dp(14) })
        row.minimumHeight = dp(34)  // more where a long name takes two lines
        list.addView(row, Row(-1, -2))
        marks += mark
        names += text
    }

    /** The console isn't at home after all: the rest of the way is another one. */
    fun instead(heading: String, found: String, steps: List<String>) {
        title.text = heading
        while (marks.size > 1) {
            list.removeViewAt(marks.size - 1)
            marks.removeAt(marks.size - 1)
            names.removeAt(names.size - 1)
        }
        set(0, State.SKIPPED, found)
        steps.forEach(::add)
        now = 0
        go(1)
    }

    /** Everything before [step] is done. */
    fun go(step: Int, name: String? = null) {
        if (step !in marks.indices || step < now) return
        for (i in maxOf(now, 0) until step) if (marks[i].state != State.SKIPPED) set(i, State.DONE)
        if (step != now || marks[step].state != State.NOW) set(step, State.NOW)
        name?.let { names[step].text = it }
        now = step
    }

    private fun set(i: Int, state: State, name: String? = null) {
        marks[i].state = state
        name?.let { names[i].text = it }
        names[i].setTextColor(if (state == State.WAITING || state == State.SKIPPED) Look.soft else Look.ink)
        marks[i].contentDescription = when (state) {
            State.WAITING -> R.string.mark_waiting
            State.NOW -> R.string.mark_now
            State.DONE -> R.string.mark_done
            State.SKIPPED -> R.string.mark_skipped
            State.FAILED -> R.string.mark_failed
        }.let(context::getString)
    }

    /** It takes longer than one would want to look at a picture that stands still. */
    fun loud() {
        if (!quiet) return
        quiet = false
        visibility = VISIBLE
    }

    /** Stays, so that one can see how far it got. [byController] when no finger is to be expected. */
    fun fail(why: String, byController: Boolean) {
        quiet = false
        if (now in marks.indices) set(now, State.FAILED)
        trouble.text = why
        side.visibility = VISIBLE
        leave.visibility = GONE  // there's one beside the other button now
        arrange()
        visibility = VISIBLE
        again.isFocusableInTouchMode = byController
        again.requestFocus()
    }

    /** For a controller that's picked up after all: the picture has had the focus until then. */
    fun takeFocus() {
        again.isFocusableInTouchMode = true
        again.requestFocus()
    }

    fun finish() {
        marks.forEach { it.state = State.DONE }
        quiet = false
        visibility = GONE
    }

    val failed get() = visibility == VISIBLE && side.visibility == VISIBLE
    val connecting get() = visibility == VISIBLE && side.visibility != VISIBLE
}
