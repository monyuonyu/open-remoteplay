package org.helloidea.openremoteplay

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RadialGradient
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.graphics.drawable.StateListDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.TextView

/** How the first screen looks: colours, shapes and the few kinds of text on it. */
object Look {
    val ink = Color.rgb(242, 244, 255)
    val soft = Color.argb(170, 214, 220, 245)
    val good = Color.rgb(94, 226, 160)
    val asleep = Color.rgb(255, 196, 92)
    val missing = Color.rgb(150, 156, 180)
    private val start = Color.rgb(74, 108, 255)
    private val end = Color.rgb(142, 84, 255)

    fun Context.dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun round(radius: Float, fill: Int, edge: Int = Color.TRANSPARENT, edgeWidth: Int = 0) =
        GradientDrawable().apply {
            cornerRadius = radius
            setColor(fill)
            if (edgeWidth > 0) setStroke(edgeWidth, edge)
        }

    fun card(c: Context) = round(c.dp(28).toFloat(), Color.argb(20, 255, 255, 255), Color.argb(28, 255, 255, 255), c.dp(1))

    /** With a clear ring around it while a remote control is on it. */
    private fun withStates(c: Context, normal: Drawable, focused: Drawable, radius: Float): Drawable {
        val states = StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_focused), focused)
            addState(intArrayOf(), normal)
        }
        return RippleDrawable(ColorStateList.valueOf(Color.argb(60, 255, 255, 255)), states, round(radius, Color.WHITE))
    }

    fun primary(c: Context): Drawable {
        val r = c.dp(30).toFloat()
        fun fill(ring: Boolean) = GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, intArrayOf(start, end)).apply {
            cornerRadius = r
            if (ring) setStroke(c.dp(3), Color.WHITE)
        }
        return withStates(c, fill(false), fill(true), r)
    }

    fun segment(c: Context, chosen: Boolean): Drawable {
        val r = c.dp(18).toFloat()
        val fill = if (chosen) Color.argb(48, 255, 255, 255) else Color.TRANSPARENT
        return withStates(c, round(r, fill), round(r, fill, Color.WHITE, c.dp(2)), r)
    }

    fun quiet(c: Context): Drawable {
        val r = c.dp(22).toFloat()
        return withStates(c, round(r, Color.TRANSPARENT), round(r, Color.TRANSPARENT, Color.WHITE, c.dp(2)), r)
    }

    fun track(c: Context) = round(c.dp(20).toFloat(), Color.argb(70, 0, 0, 0))

    fun text(c: Context, words: String, size: Float, colour: Int = ink, bold: Boolean = false) = TextView(c).apply {
        text = words
        textSize = size
        setTextColor(colour)
        if (bold) typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
    }

    /** Text to press, with a finger or a remote control. Smaller where there isn't the room, as in other languages. */
    fun button(c: Context, words: String, size: Float, look: Drawable, shrink: Boolean = true, action: () -> Unit) = text(c, words, size, bold = true).apply {
        gravity = Gravity.CENTER
        maxLines = 1
        if (shrink) {
            setAutoSizeTextTypeUniformWithConfiguration(9, size.toInt(), 1, TypedValue.COMPLEX_UNIT_SP)
            setPadding(c.dp(4), 0, c.dp(4), 0)
        }
        background = look
        isClickable = true
        isFocusable = true
        setOnClickListener { action() }
        setOnFocusChangeListener { v: View, on: Boolean ->
            v.animate().scaleX(if (on) 1.03f else 1f).scaleY(if (on) 1.03f else 1f).setDuration(120).start()
        }
    }

    fun field(c: Context, hint: String, type: Int) = EditText(c).apply {
        this.hint = hint
        inputType = type
        textSize = 17f
        setTextColor(ink)
        setHintTextColor(Color.argb(110, 214, 220, 245))
        val r = c.dp(16).toFloat()
        val fill = Color.argb(70, 0, 0, 0)
        background = StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_focused), round(r, fill, Color.argb(200, 255, 255, 255), c.dp(2)))
            addState(intArrayOf(), round(r, fill, Color.argb(60, 255, 255, 255), c.dp(1)))
        }
        setPadding(c.dp(16), 0, c.dp(16), 0)
    }

    /** Night blue with two faint lights in it. */
    class Backdrop : Drawable() {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        override fun draw(canvas: Canvas) {
            val w = bounds.width().toFloat()
            val h = bounds.height().toFloat()
            if (w <= 0 || h <= 0) return
            val far = maxOf(w, h)
            fun wash(shader: Shader) {
                paint.shader = shader
                canvas.drawRect(0f, 0f, w, h, paint)
            }
            wash(LinearGradient(0f, 0f, 0f, h, Color.rgb(14, 18, 40), Color.rgb(5, 6, 14), Shader.TileMode.CLAMP))
            wash(RadialGradient(w * .12f, h * .05f, far * .62f, Color.argb(110, 70, 92, 255), Color.TRANSPARENT, Shader.TileMode.CLAMP))
            wash(RadialGradient(w * .95f, h * .98f, far * .58f, Color.argb(80, 150, 70, 255), Color.TRANSPARENT, Shader.TileMode.CLAMP))
        }
        override fun setAlpha(alpha: Int) = Unit
        override fun setColorFilter(filter: ColorFilter?) = Unit
        @Deprecated("Deprecated in Java")
        override fun getOpacity() = PixelFormat.OPAQUE
    }

    /** A triangle to go with the word on the button. */
    class Play(private val size: Int) : Drawable() {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE }
        private val shape = Path()
        override fun getIntrinsicWidth() = size
        override fun getIntrinsicHeight() = size
        override fun draw(canvas: Canvas) {
            val b = bounds
            shape.rewind()
            shape.moveTo(b.left + b.width() * .16f, b.top + b.height() * .08f)
            shape.lineTo(b.left + b.width() * .92f, b.exactCenterY())
            shape.lineTo(b.left + b.width() * .16f, b.bottom - b.height() * .08f)
            shape.close()
            canvas.drawPath(shape, paint)
        }
        override fun setAlpha(alpha: Int) = Unit
        override fun setColorFilter(filter: ColorFilter?) = Unit
        @Deprecated("Deprecated in Java")
        override fun getOpacity() = PixelFormat.TRANSLUCENT
    }

    /** For a button in the browser, which colours it itself. */
    fun check(c: Context): Bitmap = Bitmap.createBitmap(c.dp(24), c.dp(24), Bitmap.Config.ARGB_8888).also { b ->
        val d = b.width / 24f
        val line = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 2.6f * d
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        Canvas(b).drawPath(Path().apply {
            moveTo(5 * d, 13 * d)
            lineTo(10 * d, 18 * d)
            lineTo(19.5f * d, 7 * d)
        }, line)
    }

    class Dot(private val size: Int, colour: Int) : Drawable() {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = colour }
        override fun getIntrinsicWidth() = size
        override fun getIntrinsicHeight() = size
        override fun draw(canvas: Canvas) = canvas.drawCircle(bounds.exactCenterX(), bounds.exactCenterY(), bounds.width() / 2f, paint)
        override fun setAlpha(alpha: Int) = Unit
        override fun setColorFilter(filter: ColorFilter?) = Unit
        @Deprecated("Deprecated in Java")
        override fun getOpacity() = PixelFormat.TRANSLUCENT
    }
}
