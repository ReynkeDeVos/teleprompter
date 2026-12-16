# Functions as values

Pass a function to **map** to take 10% off each price in a list.

## Passing a function

What’s the first argument to `map`? *Pause*, then run the example.

```python
def discount(price):
    # ! Leave the original price unchanged.
    return price * 0.9

prices = [10, 20, 30]
# ? When does discount run?
print(list(map(discount, prices)))
```

> Live demo. Replace `discount` with `discount()` in the call to `map`. Read the error together.

## The same idea in TypeScript

```typescript
const prices = [10, 20, 30];
const discount = (price: number) => price * 0.9;

// * The original array stays intact.
const result = prices.map(discount);
// TODO: Compare the result with Python.
console.log(result);
```

## Check your understanding

- Which values are in the new list?
- What happens with an empty list?
- How would you take a flat €2 off each price?

## Try it in C#

```csharp
var prices = new[] { 10m, 20m, 30m };
// ? When are the new prices calculated?
var discounted = prices.Select(price => price * 0.9m);

foreach (var price in discounted)
{
    Console.WriteLine(price);
}
```
