-- Deterministic demo data: 100 users with ids 1..100.
-- WARNING: this resets the users table.

DELETE FROM users;
DELETE FROM sqlite_sequence WHERE name = 'users';

WITH RECURSIVE seq(x) AS (
    SELECT 1
    UNION ALL
    SELECT x + 1 FROM seq WHERE x < 100
)
INSERT INTO users (name, email)
SELECT 'User ' || x, 'user' || x || '@example.com'
FROM seq;
