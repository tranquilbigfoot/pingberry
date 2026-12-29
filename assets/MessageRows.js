// What a MessageList shows, one copy per list (no .pragma library). As plain JavaScript, because
// a QML variant or a data model converts everything again each time it is read.

var list = []     // the rows, the newest first. The model has the same, in the same places.
var pending = []  // loaded messages that have no row yet, the oldest first
