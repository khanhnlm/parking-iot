require('dotenv').config();
const express = require('express');
const cors = require('cors');
const http = require('http');
const { Server } = require('socket.io');

const realtime = require('./realtime');
const expireJob = require('./jobs/expireReservations');

const authRoutes = require('./routes/auth');
const userRoutes = require('./routes/users');
const slotRoutes = require('./routes/slots');
const { ensureSlotsInitialized } = slotRoutes;
const sessionRoutes = require('./routes/sessions');
const gateRoutes = require('./routes/gate');
const settingsRoutes = require('./routes/settings');
const adminRoutes = require('./routes/admin');
const parkRoutes = require('./routes/park');
const { pool } = require('./db');
const { ensureGateCommandSchema } = require('./gateCommands');
const { ensureParkCommandSchema } = require('./parkCommands');
const { ensurePasswordRecoverySchema } = require('./passwordRecovery');
const { repairOrphanSessions } = require('./parkStartup');

const app = express();
app.use(cors());
app.use(express.json());

app.get('/', (req, res) => {
  res.json({ status: 'online', service: 'Smart Parking API', time: new Date().toISOString() });
});

app.use('/api/auth', authRoutes);
app.use('/api/users', userRoutes);
app.use('/api/slots', slotRoutes);
app.use('/api/sessions', sessionRoutes);
app.use('/api/gate', gateRoutes);
app.use('/api/settings', settingsRoutes);
app.use('/api/admin', adminRoutes);
app.use('/api/park', parkRoutes);

app.use((req, res) => res.status(404).json({ error: 'Không tìm thấy endpoint' }));

const server = http.createServer(app);
const io = new Server(server, { cors: { origin: '*' } });
realtime.init(io);

io.on('connection', (socket) => {
  socket.on('disconnect', () => {});
});

const PORT = process.env.PORT || 4000;
async function start() {
  await ensurePasswordRecoverySchema(pool);
  await ensureGateCommandSchema(pool);
  await ensureParkCommandSchema(pool);
  await ensureSlotsInitialized();
  await repairOrphanSessions(pool);
  server.listen(PORT, () => {
    console.log(`Smart Parking API đang chạy tại http://localhost:${PORT}`);
    expireJob.start();
  });
}
start().catch(err => {
  console.error('Không thể khởi động backend:', err);
  process.exit(1);
});
