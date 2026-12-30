package org.helloidea.openremoteplay

import android.net.Uri

/** Signing in with a page of our own on the machine that runs the emulator: Sony's isn't for tests. */
class SignInStage : MainActivity() {
    override fun signInPage(): Uri = Uri.parse("http://10.0.2.2:8000/")
}
