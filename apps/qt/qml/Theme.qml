import QtQuick

QtObject {
    readonly property color canvas: "#171817"
    readonly property color surface: "#20211F"
    readonly property color raised: "#30312D"
    readonly property color hover: "#272824"
    readonly property color border: "#3A3B36"
    readonly property color ink: "#F3F1E9"
    readonly property color secondary: "#BBBDB3"
    readonly property color muted: "#A2A59A"
    readonly property color accent: "#E9A66C"
    readonly property color accentHover: "#F2BA8C"
    readonly property color accentPressed: "#D49258"
    readonly property color accentInk: "#252018"
    readonly property color success: "#B4D7B1"
    readonly property color danger: "#F1A39A"
    readonly property int panelRadius: 12
    readonly property int controlRadius: 6
    readonly property string sansFont: Qt.platform.os === "windows" ? "Segoe UI" : "DejaVu Sans"
    readonly property string monoFont: Qt.platform.os === "windows" ? "Consolas" : "DejaVu Sans Mono"

    function statusLabel(status: string): string {
        switch (status) {
        case "done":
            return "Done";
        case "active":
            return "Processing";
        case "failed":
            return "Failed";
        case "cancelled":
            return "Cancelled";
        default:
            return "Queued";
        }
    }

    function statusColor(status: string): color {
        if (status === "done")
            return success;
        if (status === "active")
            return accent;
        if (status === "failed")
            return danger;
        return secondary;
    }

    function statusGround(status: string): color {
        if (status === "done")
            return "#29382A";
        if (status === "active")
            return "#3E3023";
        if (status === "failed")
            return "#412D29";
        return raised;
    }
}
