package org.helloidea.openremoteplay

import android.util.Log

/** The game's screen without a console: `scene` says how far it gets. For smoke-test.sh. */
class Stage : PlayActivity() {
    private val scene get() = intent.getStringExtra("scene") ?: "playing"
    private var kilobytes = 0

    override fun reach(a: Attempt) {
        Log.i("RemotePlay", "stage: $scene")
        when (scene) {
            "connecting" -> Unit
            "stuck" -> while (true) Thread.sleep(1000)  // as when PSN takes its time; the screen mustn't care
            "lost" -> if (a.sleep(1000)) onEvent(a, Native.RETRY, "")
            "no-path", "way" -> {
                showWayFromAfar(a)
                show(a) { go(3) }
                if (scene == "no-path" && a.sleep(500)) fail(a, getString(R.string.psn_no_path))
            }
            else -> if (a.sleep(500)) onEvent(a, Native.PLAYING, "")
        }
    }

    override fun line(): IntArray? {
        kilobytes += 1100
        return intArrayOf(1, if (scene == "busy") 1500 else 0, kilobytes, 0, 0, 0)
    }

    override fun away() = scene == "busy"
}
