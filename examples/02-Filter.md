# Filtern mit Prädikaten

Heute behalten wir nur die Preise, die **mindestens 20 Euro** betragen.

```javascript
const preise = [10, 20, 30];
// ? Was passiert bei genau 20 Euro?
const auswahl = preise.filter(preis => preis >= 20);
console.log(auswahl);
```

| Methode | Ergebnis |
| --- | --- |
| `map` | Ein neuer Wert pro Element |
| `filter` | Alle passenden Elemente |
