// Virtual keyboard host for the widgets UI.
//
// Debian's Qt 6 QtVirtualKeyboard is built WITHOUT desktop integration, so the
// platform input context calls showInputPanel() and nothing appears unless the
// application hosts InputPanel itself. The Qt 5 build did this from the QML
// overlay (VirtualKeyboardPanel.qml, loaded by main.qml); this is the same
// trick, hosted in a QQuickWidget now that the shell is pure widgets.
//
// Visibility is driven by InputPanel.active — the same binding the Qt 5 panel
// used. QInputMethod::visibleChanged is NOT a reliable substitute: it does not
// track this panel's state, so keying off it left the keyboard failing to pop
// up when a web field took focus.

import QtQuick
import QtQuick.VirtualKeyboard
import QtQuick.VirtualKeyboard.Settings

Item {
    id: root

    // Mirrored to C++ so the widget can show/hide itself in the layout.
    property bool keyboardActive: (inputPanel.active && autoShow) || forceVisible

    // False: a tapped field does not raise the keyboard by itself; only the
    // toolbar's Keyboard button (forceVisible) does. WB_KEYBOARD_POPUP=off.
    property bool autoShow: true

    // Set from the toolbar's keyboard button. Shows the panel even when the
    // input context has not activated it — the manual override for when the
    // keyboard does not come up on its own.
    property bool forceVisible: false

    // Keyboard height as a fraction of the panel width. The style's own
    // 2560x800 design ratio yields rows too short to hit on a touch screen at
    // this resolution, so the design height is overridden.
    //
    // Qt gives every layout the same panel height, so this is the single knob
    // for how tall the keyboard is: raise it for taller keys, lower it for a
    // shorter keypad. 0.465 suits the three-row letter layout (the digit row
    // was removed); it was 0.62 when that layout had four rows.
    property real heightRatio: 0.465
    // The style sizes everything by scaleHint = keyboard width / design width,
    // so a narrow keyboard gets tiny letters unless the design width narrows
    // with it. C++ sets this when it narrows the panel; 2560 is the style's
    // own value, for the full-width case.
    property real designWidth: 2560

    // Width is set from C++ to the window width; height follows the keyboard,
    // collapsing to zero when it is not wanted.
    //
    // The widget is never hidden — hiding a QQuickWidget stops its scene
    // updating, and the keyboard then came back with no height at all even
    // though the input method had asked for it.
    width: 800
    height: keyboardActive ? inputPanel.height : 0

    Component.onCompleted: {
        // The T420 terminal's keyboard: red lettering on dark keys. Shipped in
        // the package and found via the import path added in C++. Falls back to
        // the default style with a warning if the style is missing.
        VirtualKeyboardSettings.styleName = "robot"
        VirtualKeyboardSettings.locale = "en_GB"
    }

    InputPanel {
        id: inputPanel
        width: root.width
        anchors.bottom: parent.bottom
        visible: root.keyboardActive

        // Stretch the key rows to a usable height. keyboardDesignHeight is the
        // reference the style scales against, so lowering it relative to the
        // design width makes each row taller for the same panel width.
        Binding {
            target: inputPanel.keyboard.style
            property: "keyboardDesignWidth"
            value: root.designWidth
        }
        Binding {
            target: inputPanel.keyboard.style
            property: "keyboardDesignHeight"
            value: root.designWidth * root.heightRatio
        }
    }
}
