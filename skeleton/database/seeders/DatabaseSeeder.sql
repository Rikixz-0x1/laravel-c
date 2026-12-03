-- Seed the application database.
INSERT INTO users (name, email, password)
SELECT 'Demo User', 'demo@example.com', NULL
WHERE NOT EXISTS (SELECT 1 FROM users WHERE email = 'demo@example.com');
