function toPublicUser(user) {
  return {
    id: user.id,
    phone_number: user.phone_number,
    full_name: user.full_name,
    license_plate: user.license_plate,
    wallet_balance: Number(user.wallet_balance),
    role: user.role || 'USER',
    is_active: user.is_active !== false,
    created_at: user.created_at,
  };
}

module.exports = { toPublicUser };
