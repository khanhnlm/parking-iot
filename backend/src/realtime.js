// Module nhỏ giữ instance Socket.IO dùng chung cho các route, để phát sự
// kiện realtime cho app (thay cho .snapshots() của Firestore).
let io = null;

function init(serverIo) {
  io = serverIo;
}

function emit(event, payload) {
  if (io) io.emit(event, payload);
}

module.exports = { init, emit };
