package com.cb2.online

import android.view.KeyEvent

/** Android key codes -> the numbers the game uses for keys (GLFW's) and for game pad buttons (GLFW's gamepad order). */
object KeyMap {
    fun glfwKey(code: Int): Int = when (code) {
        in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z -> 65 + (code - KeyEvent.KEYCODE_A)
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> 48 + (code - KeyEvent.KEYCODE_0)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12 -> 290 + (code - KeyEvent.KEYCODE_F1)
        KeyEvent.KEYCODE_SPACE -> 32
        KeyEvent.KEYCODE_COMMA -> 44
        KeyEvent.KEYCODE_MINUS -> 45
        KeyEvent.KEYCODE_PERIOD -> 46
        KeyEvent.KEYCODE_SLASH -> 47
        KeyEvent.KEYCODE_SEMICOLON -> 59
        KeyEvent.KEYCODE_EQUALS -> 61
        KeyEvent.KEYCODE_APOSTROPHE -> 39
        KeyEvent.KEYCODE_LEFT_BRACKET -> 91
        KeyEvent.KEYCODE_BACKSLASH -> 92
        KeyEvent.KEYCODE_RIGHT_BRACKET -> 93
        KeyEvent.KEYCODE_GRAVE -> 96
        KeyEvent.KEYCODE_ESCAPE -> 256
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> 257
        KeyEvent.KEYCODE_TAB -> 258
        KeyEvent.KEYCODE_DEL -> 259
        KeyEvent.KEYCODE_INSERT -> 260
        KeyEvent.KEYCODE_FORWARD_DEL -> 261
        KeyEvent.KEYCODE_DPAD_RIGHT -> 262
        KeyEvent.KEYCODE_DPAD_LEFT -> 263
        KeyEvent.KEYCODE_DPAD_DOWN -> 264
        KeyEvent.KEYCODE_DPAD_UP -> 265
        KeyEvent.KEYCODE_PAGE_UP -> 266
        KeyEvent.KEYCODE_PAGE_DOWN -> 267
        KeyEvent.KEYCODE_MOVE_HOME -> 268
        KeyEvent.KEYCODE_MOVE_END -> 269
        KeyEvent.KEYCODE_CAPS_LOCK -> 280
        KeyEvent.KEYCODE_SHIFT_LEFT -> 340
        KeyEvent.KEYCODE_CTRL_LEFT -> 341
        KeyEvent.KEYCODE_ALT_LEFT -> 342
        KeyEvent.KEYCODE_SHIFT_RIGHT -> 344
        KeyEvent.KEYCODE_CTRL_RIGHT -> 345
        KeyEvent.KEYCODE_ALT_RIGHT -> 346
        else -> -1
    }

    /** GLFW gamepad button index of a game pad key, or -1. (L2 / R2 are triggers: axes 4 and 5.) */
    fun padButton(code: Int): Int = when (code) {
        KeyEvent.KEYCODE_BUTTON_A -> 0
        KeyEvent.KEYCODE_BUTTON_B -> 1
        KeyEvent.KEYCODE_BUTTON_X -> 2
        KeyEvent.KEYCODE_BUTTON_Y -> 3
        KeyEvent.KEYCODE_BUTTON_L1 -> 4
        KeyEvent.KEYCODE_BUTTON_R1 -> 5
        KeyEvent.KEYCODE_BUTTON_SELECT -> 6
        KeyEvent.KEYCODE_BUTTON_START -> 7
        KeyEvent.KEYCODE_BUTTON_MODE -> 8
        KeyEvent.KEYCODE_BUTTON_THUMBL -> 9
        KeyEvent.KEYCODE_BUTTON_THUMBR -> 10
        KeyEvent.KEYCODE_DPAD_UP -> 11
        KeyEvent.KEYCODE_DPAD_RIGHT -> 12
        KeyEvent.KEYCODE_DPAD_DOWN -> 13
        KeyEvent.KEYCODE_DPAD_LEFT -> 14
        else -> -1
    }
}
