import QtQuick
import QtQuick.Controls

// A page that scrolls when its content is taller than the window, and fills
// the window otherwise, so a page's bottom button stays at the bottom. Its
// height is set by the parent (the page stack), which breaks the feedback a
// ScrollView has between its content size and its own.
Flickable {
    id: view
    default property alias content: holder.children
    contentWidth: width
    contentHeight: holder.height
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    Item {
        id: holder
        width: view.width
        height: Math.max(view.height, firstChild ? firstChild.implicitHeight + firstChild.anchors.topMargin + firstChild.anchors.bottomMargin : 0)
        readonly property var firstChild: children.length > 0 ? children[0] : null
    }
}
