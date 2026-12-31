import QtQuick
import QtQuick.Controls.Basic

/* One area of docks (DockManager fills it). Hidden while it has none;
 * DockManager says so once it has rebuilt the area, so that emptying it on
 * the way does not hide it and lose its size. */
SplitView {
    id: area
    property bool hasDocks: false
    property Item fillHandle: null  // PairHandle
    property Item usualFill: null
    visible: hasDocks
    handle: PairHandle { split: area }
}
