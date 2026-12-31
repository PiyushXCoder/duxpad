import QtQuick

// Runs before the plugin loads: can this computer use the native part?
QtObject {
    function check() {
        const probe = Qt.createComponent(Qt.resolvedUrl("core/NoteStore.qml"), Component.PreferSynchronous);
        if (probe.status !== Component.Error)
            return null;
        return {
            title: "Duxpad can't run on this system",
            details: "Its native part did not load. If you just installed or updated Duxpad, run \"dms restart\" first.\n\n"
                + "The prebuilt one needs a 64-bit Intel or AMD processor and Qt 6.8 or newer.\n\n"
                + "You can build it yourself: https://github.com/PiyushXCoder/duxpad#install\n\n" + probe.errorString().trim()
        };
    }
}
