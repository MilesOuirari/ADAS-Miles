# From here to the Play Store

Things that only the owner of the app can do, in a sensible order. Rules of Google and laws change:
check each point when you get there. This list is no legal advice.

## Decide first

- [ ] **Name.** "ADAS Miles" is a working title. MILES is the brand of a German car-sharing company, so look for
      another name and check it in the registers of DPMA and EUIPO. Change it in `app/src/main/res/values/app.xml`
      and in the texts of `ui`.
- [ ] **Application id.** `com.adasmiles.app` can never be changed after the first upload. Change it before, if the name changes.
- [ ] **Who sells it?** You as a person, or a company with limited liability. Ask about insurance: an app that warns
      drivers can be blamed for an accident.

## Test

- [ ] Go through [phone-test.md](phone-test.md) on at least three phones: a cheap one, a middle one, an expensive one.
- [ ] Drive a few hundred kilometres in Germany and count false and missed warnings. The desktop tests used American roads.

## Legal

- [ ] A lawyer reads the safety notice, the terms and [privacy-policy.md](privacy-policy.md), and answers: product liability,
      the EU AI Act, section 23 StVO (use of the phone while driving), the incident video, and the advice of the accident help.
- [ ] Once a year: are the numbers in the accident help still right? 112, 110 and the German insurers' line 0800 250 260 0.
- [ ] Fill in `[...]` in the privacy policy and put it on a web page.
- [ ] Provider details (name, address, e-mail) are required in Germany: `app/src/main/res/values/provider.xml`.
- [ ] A tax adviser looks at an exported logbook before you advertise it with the word "Fahrtenbuch".

## Key

The key that signs the app proves that updates are yours. **Make it yourself, keep two copies, never put it into git.**

    keytool -genkeypair -keystore upload.jks -alias upload -keyalg RSA -keysize 4096 -validity 10000

Then create `mobile/android/keystore.properties` (git ignores it):

    file=/path/to/upload.jks
    password=...
    alias=upload
    keyPassword=...

`./gradlew :app:bundleRelease` writes the file for the store to `app/build/outputs/bundle/release/`.

## Play Console

- [ ] Open a developer account (one-time fee) and switch on Play App Signing.
- [ ] New personal accounts must first run a closed test with a number of testers for two weeks.
- [ ] **Products.** The ids must be exactly these:

  | Product | Id | Plans | Suggested price |
  |---|---|---|---|
  | Subscription | `pro` | `monthly`, `yearly` | €4.99, €39.99 |
  | One-time purchase | `holiday_pass` | valid for 30 days | €3.99 |

  The 14 free days are part of the app. Do not add a trial in the store as well.
- [ ] **Foreground service.** The form asks why the app uses the camera and the location while another app is in front. Answer:
      driving display with collision warnings that the driver starts by hand, goes on while the map app is in front, and ends in the app
      or in its notification. A short video of this is required.
- [ ] **Data safety.** The app itself collects and shares nothing. Say that the location is processed on the phone, and mention the
      address search of Android, which the user can switch off.
- [ ] **Category** "Maps & Navigation", content rating without anything unusual.
- [ ] Never write "prevents accidents", "autopilot" or "legal logbook". Write "assists", "display", "logbook you can export".
- [ ] Do not add speed camera warnings: they are not allowed while driving in Germany.

## After the start

- [ ] Look at crashes per phone model in the Play Console every day in the first weeks, and exclude models that do not work.
- [ ] Raise `versionCode` for every upload.
