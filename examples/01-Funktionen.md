# Funktionen als Werte

Eine Funktion lässt sich wie jeder andere **Wert** weitergeben. Wir starten mit einer Liste von Preisen und berechnen für jeden Preis den Rabatt.

## Eine Funktion übergeben

Was bekommt `map` als erstes Argument? *Kurz warten*, dann das Beispiel ausführen.

```python
def rabatt(preis):
    # ! Der Originalpreis bleibt unverändert.
    return preis * 0.9

preise = [10, 20, 30]
# ? Wann wird rabatt aufgerufen?
print(list(map(rabatt, preise)))
```

> Wechsel zur Live-Demo. Jetzt die Klammern hinter `rabatt` ergänzen und den Fehler gemeinsam lesen.

## Dasselbe Prinzip in TypeScript

```typescript
const preise = [10, 20, 30];
const rabatt = (preis: number) => preis * 0.9;

// * Die ursprüngliche Liste bleibt erhalten.
const ergebnis = preise.map(rabatt);
// TODO: Ergebnis mit Python vergleichen
console.log(ergebnis);
```

## Gemeinsam prüfen

- Welche Werte sind in der neuen Liste?
- Was passiert mit einer leeren Liste?
- Wie würde sich ein fester Rabatt von zwei Euro auswirken?

## Transfer nach C#

```csharp
var preise = new[] { 10m, 20m, 30m };
// ? Wann werden die Werte berechnet?
var reduziert = preise.Select(preis => preis * 0.9m);

foreach (var preis in reduziert)
{
    Console.WriteLine(preis);
}
```
