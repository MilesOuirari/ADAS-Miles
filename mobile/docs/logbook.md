# Logbook

Code: `Logbook`, `LogbookEntry.facts`, `LogbookReport` and the CSV export in `android/trip`; the drive module stores
the entries and draws the PDF.

> **Acceptance by a tax office is not guaranteed.** Nobody approves logbook apps in advance: the tax office of the
> driver decides in every single case, on the complete logbook and on how it was kept. The app helps to meet the
> requirements below. It is not tax advice. This has to be said in the app and on every export as well.

## What German law asks for

| Requirement | Source | In the app |
|---|---|---|
| Date and odometer at the beginning and end of every business trip | R 8.1 (9) no. 2 LStR | Recorded by itself; the odometer continues from the value the driver entered |
| Destination, and the route if there was a detour | same | Place from the position or as entered; field "detour" |
| Purpose and business partners visited | same | Entered by the driver; if missing, the export says so |
| Private trips: kilometres are enough | same | Places, partners and notes of private trips are not written at all |
| Home to work: a short note is enough | same | Own kind of trip with this note |
| Electronic form is allowed if it tells the same as one on paper, and later changes are impossible or documented | same; BMF letter of 3 March 2022, no. 28 | Entries are never changed, only followed by a new version; every export shows the history |
| Kept promptly and in closed form, all trips in their order with the odometer reached | BFH 9 Nov 2005, VI R 27/05 | One chain of numbered entries; kilometres that no trip explains are shown |
| Purpose and partner entered within seven calendar days count as prompt, if the trips with date, odometer and destination are recorded automatically at their end and all other trips are counted as private | BMF letter, no. 29 | Time of every entry is stored; later reasons are marked. The letter speaks of a web portal; whether an app on the phone is treated the same is not decided there |
| Everything must be found in the logbook itself; stages of one journey may be joined | BFH 16 Mar 2006, VI R 87/04 | Every row is complete; trips are not joined |
| Destination precise enough, street names alone are not | BFH 1 Mar 2012, VI R 33/10 | The driver should enter customer and town. A place found from the position is only a proposal |
| Small faults do no harm if everything is plausible | BFH 10 Apr 2008, VI R 38/06 | |
| Without a proper logbook the 1 % rule applies; an estimate is not possible | BFH 16 Nov 2005, VI R 64/04 | |
| Rules for electronic records (GoBD) | BMF letter of 28 Nov 2019, named in no. 28 | Export in readable form. Keeping the records for the legal period is up to the driver |

Sources, read in December 2026: wage tax guidelines [R 8.1 LStR](https://datenbank.nwb.de/Dokument/1000289_8___1/) and
notes [H 8.1 (9-10) LStH](https://datenbank.nwb.de/Dokument/1077333_8___1___9___10___/); letter of the Federal Ministry of
Finance (BMF) of 3 March 2022, IV C 5 - S 2334/21/10004 :001, BStBl I 2022 p. 232. Of the judgments of the Federal Fiscal
Court (BFH), VI R 27/05 and VI R 33/10 were read in full, the others as the notes H 8.1 sum them up.

Other countries have other rules. The logbook contains the usual facts, but only the German ones were checked.

## An entry

Finishing a trip and every later change append one entry with

- `sequence`: 1, 2, 3 … without gaps, over all cars,
- `tripId`, `writtenMillis`: which trip, and when the entry was written,
- `content`: the text below,
- `previousHash`: hash of the entry before, empty for the first one,
- `hash`: SHA-256, 64 small hexadecimal digits, of `sequence`, `tripId`, `writtenMillis`, `previousHash` and
  `content`, joined by line feeds, as UTF-8.

The content always has these lines in this order; `\` and line breaks in values are written as `\\` and `\n`.

```
miles-logbook=1
car=7
carName=Golf
plate=B-AM 123
start=2026-03-02T08:15:00+01:00
end=2026-03-02T08:45:00+01:00
odometerStart=1000.0
odometerEnd=1020.0
distance=20.0
purpose=BUSINESS
from=Bonn
to=Köln
destination=Müller GmbH, Köln
reason=Angebot besprechen
partner=Frau Müller
detour=
note=
```

`purpose` is `OPEN`, `PRIVATE`, `BUSINESS`, `COMMUTE` or `PRACTICE`. For private and practice trips everything from
`from` on stays empty. A trip that was first entered as business and then changed to private keeps its older version
in the chain, because nothing may be removed; reports and exports no longer show those places and names.

Deleting a single trip removes its recording and diagrams, not its entries: a logbook with holes is none. The app says
so before. The same holds for a deleted car, whose logbook can still be exported. Only "Delete all trips" removes everything.

## What the chain proves

| Change | Noticed? |
|---|---|
| Content, time or trip of an entry changed | Yes, `CHANGED` |
| Entry removed from the beginning or the middle | Yes, `MISSING` with its number |
| Entries exchanged or repeated | Yes, `MOVED` |
| An entry written anew with a matching hash | Yes, the next one becomes `DETACHED` |
| Newest entries cut off | Only with the hash of a later entry, for example from an export |
| The whole chain computed anew by somebody with full access to the phone | Only with a hash from an earlier export |
| A wrong statement by the driver | No |

There is no secret in the phone that could prevent the last three: a key inside an app can be read by the owner of the
phone. So the strongest protection is an export now and then that leaves the phone, for example by mail to the
employer or the tax adviser. It shows the number and the checksum of its last entry, and `Logbook.damage(entries, known)`
compares a chain with them.

## Checks in the report

`LogbookReport.of(entries)` works only on the protected entries, not on the trip list. It gives one row per trip with
latest state, times of writing, all changes and notes:

- `OPEN_PURPOSE`, `NO_DESTINATION`, `NO_REASON`, `NO_PARTNER`, `NO_ODOMETER`: something is missing.
- `LATE_REASON`: the reason was first entered more than seven calendar days after the trip, by the local date of the trip.
- `KM_MISSING`, `KM_BACKWARDS`: odometer at the start differs by 1 km or more from the end of the trip before.
  Smaller differences come from rounding. The sum of the missing kilometres is part of the report.
- `CLOCK_CHANGED`: the entry is dated before the one in front of it.
- `DAMAGED`: the entry does not match its own checksum.

The odometer between two entries by the driver is the last value plus the measured distance. Speedometers and position
differ by some percent, so the driver should correct it from time to time.

## CSV

One table, one line per trip, UTF-8 with byte order mark so that spreadsheets show umlauts. German: semicolon, comma as
decimal sign, `02.03.2026`. English: comma, point, `2026-03-02`. Cells with separators, quotes or line breaks are quoted.
Text that a spreadsheet would run as a formula (beginning with `=`, `+`, `-`, `@`, tab, line break or their full-width
forms, also after spaces) gets an apostrophe in front.
