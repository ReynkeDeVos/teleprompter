# Filtering with predicates

Keep only prices of **€20 or more**.

```javascript
const prices = [10, 20, 30];
// ? What happens at exactly €20?
const selection = prices.filter(price => price >= 20);
console.log(selection);
```

| Method | Result |
| --- | --- |
| `map` | One new value per item |
| `filter` | Only the items that match |
