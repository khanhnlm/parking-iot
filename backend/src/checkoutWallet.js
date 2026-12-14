// Call inside the checkout transaction, after locking the active session.
// Booking/extension fees are separate from the hourly parking charge.
async function chargeCheckoutWallet(client, session, totalFee) {
  if (!session.user_id) return null; // Walk-in RFID customer pays at the gate.
  const { rows } = await client.query(
    'SELECT * FROM users WHERE id = $1 FOR UPDATE', [session.user_id]
  );
  if (!rows[0]) throw new Error('Checkout user not found');
  const balance = Number(rows[0].wallet_balance);
  if (!Number.isFinite(totalFee) || totalFee < 0 || !Number.isFinite(balance)) {
    throw new Error('Invalid checkout amount');
  }
  const newBalance = Math.round((balance - totalFee) * 100) / 100;
  if (newBalance < 0) {
    const requiredTopup = Math.ceil(-newBalance);
    const error = new Error(`Bạn phải nạp thêm ${requiredTopup.toLocaleString('vi-VN')}đ để lấy được xe.`);
    error.status = 402;
    error.details = { code: 'INSUFFICIENT_CHECKOUT_BALANCE', required_topup: requiredTopup,
      wallet_balance: balance, total_fee: totalFee };
    throw error;
  }
  await client.query('UPDATE users SET wallet_balance = $1 WHERE id = $2', [newBalance, session.user_id]);
  await client.query(
    `INSERT INTO wallet_transactions (user_id, session_id, type, amount, balance_after)
     VALUES ($1,$2,'parking_fee',$3,$4)`,
    [session.user_id, session.id, -totalFee, newBalance]
  );
  return newBalance;
}

module.exports = { chargeCheckoutWallet };
