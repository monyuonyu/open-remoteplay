package org.helloidea.openremoteplay

import android.content.Context
import java.io.IOException

/** What went wrong, for the person playing. Other exceptions tell too little, or too much: some quote what a server sent. */
class Trouble(private val text: Int, private vararg val with: Any) : IOException() {
    fun words(context: Context): String = context.getString(text, *with)
}

fun Throwable.words(context: Context): String = when (this) {
    is Trouble -> words(context)
    is IOException -> context.getString(R.string.psn_unreachable)
    else -> context.getString(R.string.went_wrong)
}
