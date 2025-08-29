Absolutely! Here's your handy **SQL Date & Type Conversion Cheat Sheet** 🧾—a quick reference for working with dates, intervals, and casting in SQL (especially MySQL):

---

## 🗓️ Date & Time Functions

| Function        | Description                                      | Example Usage |
|----------------|--------------------------------------------------|---------------|
| `CURDATE()`     | Returns current date (no time)                   | `SELECT CURDATE();` |
| `NOW()`         | Returns current date and time                    | `SELECT NOW();` |
| `DATE_ADD()`    | Adds interval to a date                          | `DATE_ADD('2025-08-26', INTERVAL 10 DAY)` |
| `DATE_SUB()`    | Subtracts interval from a date                   | `DATE_SUB('2025-08-26', INTERVAL 7 DAY)` |
| `DATEDIFF()`    | Returns number of days between two dates         | `DATEDIFF('2025-08-26', '2025-08-19')` |
| `DATE_FORMAT()` | Formats date into a custom string                | `DATE_FORMAT(NOW(), '%Y-%m-%d %H:%i:%s')` |
| `CAST()`        | Converts one data type to another                | `CAST('2025-08-26' AS DATETIME)` |

---

## 🔄 Common `CAST()` Targets

| Target Type     | Description                        | Example |
|-----------------|------------------------------------|---------|
| `INT` / `INTEGER` | Whole number                     | `CAST(25.65 AS INT)` |
| `FLOAT` / `DOUBLE` | Decimal number                  | `CAST('123.45' AS FLOAT)` |
| `DECIMAL`        | Fixed-point number                | `CAST('123.45' AS DECIMAL(5,2))` |
| `CHAR` / `VARCHAR` | String                          | `CAST(123 AS VARCHAR(10))` |
| `DATE`           | Date only                         | `CAST('2025-08-26 14:00:00' AS DATE)` |
| `DATETIME`       | Date and time                     | `CAST('2025-08-26' AS DATETIME)` |
| `TIME`           | Time only                         | `CAST('14:00:00' AS TIME)` |

---

## 🧪 Sample Queries

### ✅ Get records from the last 30 days:
```sql
SELECT * 
FROM ecommerce.orderv1 
WHERE created_at >= DATE_SUB(NOW(), INTERVAL 30 DAY);
```

### ✅ Get records created today:
```sql
SELECT * 
FROM ecommerce.orderv1 
WHERE created_at >= CURDATE();
```

### ✅ Get records for tomorrow:
```sql
SELECT * 
FROM ecommerce.orderv1 
WHERE created_at >= DATE_ADD(CURDATE(), INTERVAL 1 DAY)
  AND created_at < DATE_ADD(CURDATE(), INTERVAL 2 DAY);
```

---

Want me to expand this cheat sheet with time zone handling, indexing tips, or performance tricks? I’ve got plenty more up my sleeve!