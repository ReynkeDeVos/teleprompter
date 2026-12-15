var prices = new[] { 10m, 20m, 30m };
// TODO: Compare the results
Console.WriteLine(string.Join(", ", prices.Where(price => price >= 20)));
