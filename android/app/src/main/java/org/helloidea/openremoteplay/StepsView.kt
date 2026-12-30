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
import android.widget.LinearLayout
import android.widget.TextView
import org.helloidea.openremoteplay.Look.dp

/** What has to happen before there's a picture: what's done, what's going on and what's still to come. */
@SuppressLint("ViewConstructor")
class StepsView(context: Context, private val onAgain: () -> Unit, private val onBack: () -> Unit) : LinearLayout(context) {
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
    private val again = Look.button(context, "もう一度", 16f, Look.primary(context)) { onAgain() }
    private val marks = ArrayList<Mark>()
    private val names = ArrayList<TextView>()
    private var now = -1

    /** Out of sight until something goes wrong, as when only the quality changes. */
    var quiet = false

    init {
        orientation = VERTICAL
        gravity = Gravity.CENTER
        background = Look.Backdrop()
        isClickable = true  // the game's controls below aren't for now
        clipChildren = false
        val card = LinearLayout(context).apply {
            orientation = VERTICAL
            background = Look.card(context)
            setPadding(dp(30), dp(22), dp(30), dp(22))
            clipChildren = false
            clipToPadding = false
        }
        card.addView(title)
        card.addView(list, LayoutParams(-1, -2).apply { topMargin = dp(12) })
        card.addView(trouble, LayoutParams(-1, -2).apply { topMargin = dp(10) })
        buttons.addView(again, LayoutParams(0, dp(48), 1f))
        buttons.addView(Look.button(context, "戻る", 16f, Look.quiet(context)) { onBack() }, LayoutParams(0, dp(48), 1f).apply { marginStart = dp(12) })
        card.addView(buttons, LayoutParams(-1, -2).apply { topMargin = dp(14) })
        addView(card, LayoutParams(dp(430), -2))
    }

    fun begin(heading: String, steps: List<String>) {
        title.text = heading
        trouble.visibility = GONE
        buttons.visibility = GONE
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
        row.addView(mark, LayoutParams(dp(24), dp(24)))
        row.addView(text, LayoutParams(0, -2, 1f).apply { marginStart = dp(14) })
        list.addView(row, LayoutParams(-1, dp(36)))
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
            State.WAITING -> "これから"
            State.NOW -> "進行中"
            State.DONE -> "できた"
            State.SKIPPED -> "とばした"
            State.FAILED -> "できなかった"
        }
    }

    /** Stays, so that one can see how far it got. */
    fun fail(why: String) {
        quiet = false
        if (now in marks.indices) set(now, State.FAILED)
        trouble.text = why
        trouble.visibility = VISIBLE
        buttons.visibility = VISIBLE
        visibility = VISIBLE
        again.requestFocus()
    }

    fun finish() {
        marks.forEach { it.state = State.DONE }
        quiet = false
        visibility = GONE
    }

    val failed get() = buttons.visibility == VISIBLE
}
