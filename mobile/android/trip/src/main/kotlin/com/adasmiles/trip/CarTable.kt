package com.adasmiles.trip

import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.Energy.*
import com.adasmiles.trip.CarCatalogue.Entry

private const val OLD = true
private const val NEW = false

/** Columns: version, energy, mass kg, drag area m², power kW, litres, official per 100 km, which test, width m. Approximate. */
private class Table {
    val rows = mutableListOf<Entry>()

    fun type(
        model: String, german: String, energy: Energy, mass: Int, drag: Double, power: Int, litres: Double, official: Double, width: Double,
    ) { rows += Entry("", model, "", energy, mass, drag, power, litres, official, NEW, width, german) }

    fun car(brand: String, model: String, rowsOf: Model.() -> Unit) = Model(brand, model).rowsOf()

    inner class Model(private val brand: String, private val model: String) {
        fun v(
            version: String, energy: Energy, mass: Int, drag: Double, power: Int, litres: Double, official: Double, oldTest: Boolean, width: Double,
        ) { rows += Entry(brand, model, version, energy, mass, drag, power, litres, official, oldTest, width) }
    }
}

internal fun catalogue(): List<Entry> = Table().apply {
    type("Small car, petrol", "Kleinwagen, Benzin", PETROL, 1130, 0.65, 66, 1.0, 5.3, 1.75)
    type("Compact car, petrol", "Kompaktklasse, Benzin", PETROL, 1350, 0.64, 96, 1.5, 6.0, 1.80)
    type("Compact car, diesel", "Kompaktklasse, Diesel", DIESEL, 1420, 0.64, 96, 1.8, 4.9, 1.80)
    type("Mid-size car, petrol", "Mittelklasse, Benzin", PETROL, 1550, 0.62, 130, 2.0, 6.8, 1.83)
    type("Mid-size car, diesel", "Mittelklasse, Diesel", DIESEL, 1600, 0.62, 125, 2.0, 5.2, 1.83)
    type("Compact SUV, petrol", "Kompakt-SUV, Benzin", PETROL, 1500, 0.80, 105, 1.5, 6.9, 1.84)
    type("Compact SUV, diesel", "Kompakt-SUV, Diesel", DIESEL, 1650, 0.83, 110, 2.0, 6.0, 1.84)
    type("Large SUV, diesel", "Großes SUV, Diesel", DIESEL, 2150, 0.98, 190, 3.0, 7.8, 1.98)
    type("Family van, petrol", "Familienvan, Benzin", PETROL, 1550, 0.78, 105, 1.5, 6.8, 1.83)
    type("Hybrid, compact", "Hybrid, Kompaktklasse", HYBRID, 1420, 0.65, 90, 1.8, 4.6, 1.79)
    type("Electric, small", "Elektro, Kleinwagen", ELECTRIC, 1500, 0.65, 90, 0.0, 15.8, 1.76)
    type("Electric, mid-size", "Elektro, Mittelklasse", ELECTRIC, 2000, 0.64, 160, 0.0, 16.0, 1.85)
    type("Delivery van, diesel", "Transporter, Diesel", DIESEL, 2150, 1.10, 100, 2.0, 8.3, 1.95)
    type("Motorhome, diesel", "Wohnmobil, Diesel", DIESEL, 3100, 2.30, 103, 2.3, 11.0, 2.32)

    car("VW", "up!") { v("1.0, 2011-2023", PETROL, 1000, 0.67, 44, 1.0, 4.5, OLD, 1.65) }
    car("VW", "Polo") {
        v("V 1.2 TSI, 2009-2017", PETROL, 1160, 0.65, 66, 1.2, 4.8, OLD, 1.68)
        v("VI 1.0 TSI, 2017-", PETROL, 1180, 0.64, 70, 1.0, 5.3, NEW, 1.75)
    }
    car("VW", "Golf") {
        v("V 1.9 TDI, 2003-2008", DIESEL, 1350, 0.72, 77, 1.9, 5.2, OLD, 1.76)
        v("VI 1.4 TSI, 2008-2012", PETROL, 1290, 0.69, 90, 1.4, 6.2, OLD, 1.79)
        v("VII 1.4 TSI, 2012-2019", PETROL, 1290, 0.63, 92, 1.4, 5.2, OLD, 1.80)
        v("VII 1.6 TDI, 2012-2019", DIESEL, 1340, 0.62, 81, 1.6, 3.9, OLD, 1.80)
        v("VIII 1.5 TSI, 2019-", PETROL, 1380, 0.61, 96, 1.5, 5.9, NEW, 1.79)
        v("VIII 2.0 TDI, 2019-", DIESEL, 1460, 0.61, 110, 2.0, 4.6, NEW, 1.79)
    }
    car("VW", "Passat") {
        v("B7 2.0 TDI, 2010-2014", DIESEL, 1570, 0.66, 103, 2.0, 4.9, OLD, 1.82)
        v("B8 2.0 TDI, 2014-2023", DIESEL, 1560, 0.66, 110, 2.0, 5.1, NEW, 1.83)
    }
    car("VW", "Tiguan") {
        v("I 2.0 TDI, 2007-2016", DIESEL, 1650, 0.94, 103, 2.0, 6.0, OLD, 1.81)
        v("II 1.5 TSI, 2016-2023", PETROL, 1530, 0.84, 110, 1.5, 7.0, NEW, 1.84)
        v("II 2.0 TDI, 2016-2023", DIESEL, 1680, 0.84, 110, 2.0, 5.9, NEW, 1.84)
    }
    car("VW", "T-Roc") { v("1.5 TSI, 2017-", PETROL, 1370, 0.78, 110, 1.5, 6.4, NEW, 1.82) }
    car("VW", "Touran") { v("II 1.6 TDI, 2015-2020", DIESEL, 1560, 0.76, 85, 1.6, 4.4, OLD, 1.83) }
    car("VW", "Transporter / Multivan") { v("T6 2.0 TDI, 2015-", DIESEL, 2200, 1.10, 110, 2.0, 8.2, NEW, 1.90) }
    car("VW", "ID.3") { v("Pro, 2020-", ELECTRIC, 1880, 0.63, 150, 0.0, 15.6, NEW, 1.81) }
    car("VW", "ID.4") { v("Pro, 2021-", ELECTRIC, 2200, 0.72, 150, 0.0, 17.5, NEW, 1.85) }

    car("Audi", "A3") {
        v("8V 1.4 TFSI, 2012-2020", PETROL, 1320, 0.65, 110, 1.4, 4.9, OLD, 1.79)
        v("8Y 35 TFSI 1.5, 2020-", PETROL, 1400, 0.62, 110, 1.5, 5.9, NEW, 1.82)
    }
    car("Audi", "A4") {
        v("B8 2.0 TDI, 2007-2015", DIESEL, 1560, 0.62, 105, 2.0, 4.9, OLD, 1.83)
        v("B9 2.0 TDI, 2015-2024", DIESEL, 1600, 0.59, 110, 2.0, 5.2, NEW, 1.84)
    }
    car("Audi", "A6") { v("C8 40 TDI, 2018-2025", DIESEL, 1800, 0.62, 150, 2.0, 5.6, NEW, 1.89) }
    car("Audi", "Q5") { v("FY 40 TDI, 2017-2024", DIESEL, 1910, 0.80, 140, 2.0, 6.5, NEW, 1.89) }

    car("BMW", "1 Series") {
        v("F20 118d, 2011-2019", DIESEL, 1440, 0.66, 110, 2.0, 4.3, OLD, 1.77)
        v("F40 118i, 2019-2024", PETROL, 1400, 0.67, 103, 1.5, 6.2, NEW, 1.80)
    }
    car("BMW", "3 Series") {
        v("E90 320d, 2005-2012", DIESEL, 1510, 0.61, 130, 2.0, 4.8, OLD, 1.82)
        v("F30 320d, 2012-2019", DIESEL, 1530, 0.62, 140, 2.0, 4.4, OLD, 1.81)
        v("G20 320d, 2019-", DIESEL, 1610, 0.59, 140, 2.0, 5.0, NEW, 1.83)
        v("G20 320i, 2019-", PETROL, 1550, 0.59, 135, 2.0, 6.6, NEW, 1.83)
    }
    car("BMW", "5 Series") { v("G30 520d, 2017-2023", DIESEL, 1715, 0.60, 140, 2.0, 5.2, NEW, 1.87) }
    car("BMW", "X1") { v("F48 sDrive18i, 2015-2022", PETROL, 1490, 0.74, 103, 1.5, 6.7, NEW, 1.82) }

    car("Mercedes", "A-Class") {
        v("W176 A 180, 2012-2018", PETROL, 1400, 0.61, 90, 1.6, 5.6, OLD, 1.78)
        v("W177 A 180, 2018-", PETROL, 1390, 0.56, 100, 1.3, 5.9, NEW, 1.80)
    }
    car("Mercedes", "C-Class") {
        v("W204 C 220 CDI, 2007-2014", DIESEL, 1610, 0.60, 125, 2.1, 4.9, OLD, 1.77)
        v("W205 C 220 d, 2014-2021", DIESEL, 1610, 0.58, 143, 2.0, 5.3, NEW, 1.81)
        v("W206 C 200, 2021-", PETROL, 1660, 0.56, 150, 1.5, 6.6, NEW, 1.82)
    }
    car("Mercedes", "E-Class") { v("W213 E 220 d, 2016-2023", DIESEL, 1740, 0.59, 143, 2.0, 5.4, NEW, 1.85) }
    car("Mercedes", "GLC") { v("X253 220 d, 2015-2022", DIESEL, 1850, 0.81, 143, 2.0, 6.3, NEW, 1.89) }

    car("Opel", "Corsa") {
        v("D 1.2, 2006-2014", PETROL, 1140, 0.69, 63, 1.2, 5.3, OLD, 1.71)
        v("E 1.4, 2014-2019", PETROL, 1180, 0.68, 66, 1.4, 5.2, OLD, 1.75)
        v("F 1.2 Turbo, 2019-", PETROL, 1170, 0.62, 74, 1.2, 5.4, NEW, 1.77)
        v("Electric, 2020-", ELECTRIC, 1530, 0.62, 100, 0.0, 16.2, NEW, 1.77)
    }
    car("Opel", "Astra") {
        v("J 1.4 Turbo, 2009-2015", PETROL, 1440, 0.73, 103, 1.4, 5.9, OLD, 1.81)
        v("K 1.4 Turbo, 2015-2021", PETROL, 1330, 0.63, 92, 1.4, 5.1, OLD, 1.81)
    }
    car("Opel", "Insignia") { v("B 2.0 CDTI, 2017-2022", DIESEL, 1580, 0.62, 125, 2.0, 5.3, OLD, 1.86) }

    car("Ford", "Fiesta") {
        v("VI 1.25, 2008-2017", PETROL, 1100, 0.68, 60, 1.25, 5.2, OLD, 1.72)
        v("VII 1.0 EcoBoost, 2017-2023", PETROL, 1190, 0.67, 74, 1.0, 5.3, NEW, 1.74)
    }
    car("Ford", "Focus") {
        v("III 1.0 EcoBoost, 2011-2018", PETROL, 1310, 0.67, 92, 1.0, 5.0, OLD, 1.82)
        v("IV 1.5 EcoBlue, 2018-2025", DIESEL, 1410, 0.63, 88, 1.5, 4.7, NEW, 1.83)
    }
    car("Ford", "Kuga") { v("II 2.0 TDCi, 2012-2019", DIESEL, 1700, 0.86, 110, 2.0, 5.2, OLD, 1.84) }

    car("Škoda", "Fabia") {
        v("III 1.2 TSI, 2014-2021", PETROL, 1140, 0.67, 66, 1.2, 4.8, OLD, 1.73)
        v("IV 1.0 TSI, 2021-", PETROL, 1180, 0.61, 70, 1.0, 5.1, NEW, 1.78)
    }
    car("Škoda", "Octavia") {
        v("II 1.9 TDI, 2004-2012", DIESEL, 1400, 0.65, 77, 1.9, 5.1, OLD, 1.77)
        v("III 2.0 TDI, 2013-2020", DIESEL, 1420, 0.66, 110, 2.0, 4.3, OLD, 1.81)
        v("IV 2.0 TDI, 2020-", DIESEL, 1490, 0.59, 110, 2.0, 4.6, NEW, 1.83)
    }
    car("Škoda", "Superb") { v("III 2.0 TDI, 2015-2023", DIESEL, 1580, 0.64, 110, 2.0, 5.2, NEW, 1.86) }
    car("Škoda", "Enyaq") { v("80, 2021-", ELECTRIC, 2200, 0.69, 150, 0.0, 16.7, NEW, 1.88) }
    car("Seat", "Leon") { v("III 1.4 TSI, 2012-2020", PETROL, 1300, 0.65, 92, 1.4, 5.2, OLD, 1.82) }
    car("Seat", "Ibiza") { v("V 1.0 TSI, 2017-", PETROL, 1150, 0.64, 70, 1.0, 5.2, NEW, 1.78) }

    car("Renault", "Clio") {
        v("IV 0.9 TCe, 2012-2019", PETROL, 1120, 0.66, 66, 0.9, 4.5, OLD, 1.73)
        v("V 1.0 TCe, 2019-", PETROL, 1150, 0.65, 67, 1.0, 5.2, NEW, 1.80)
    }
    car("Renault", "Zoe") { v("R135, 2019-2024", ELECTRIC, 1610, 0.75, 100, 0.0, 17.4, NEW, 1.79) }
    car("Dacia", "Sandero") {
        v("III 1.0 TCe, 2021-", PETROL, 1150, 0.71, 67, 1.0, 5.3, NEW, 1.85)
        v("III 1.0 Eco-G, 2021-", LPG, 1200, 0.71, 74, 1.0, 6.6, NEW, 1.85)
    }
    car("Dacia", "Duster") { v("II 1.5 dCi, 2018-2023", DIESEL, 1420, 0.98, 85, 1.5, 5.0, NEW, 1.80) }

    car("Toyota", "Yaris Hybrid") {
        v("III 1.5, 2012-2020", HYBRID, 1170, 0.62, 74, 1.5, 3.5, OLD, 1.70)
        v("IV 1.5, 2020-", HYBRID, 1190, 0.65, 85, 1.5, 3.9, NEW, 1.75)
    }
    car("Toyota", "Corolla Hybrid") { v("XII 1.8, 2019-", HYBRID, 1420, 0.64, 90, 1.8, 4.5, NEW, 1.79) }
    car("Toyota", "RAV4 Hybrid") { v("V 2.5, 2018-", HYBRID, 1720, 0.82, 160, 2.5, 5.6, NEW, 1.86) }

    car("Hyundai", "i10") { v("III 1.0, 2019-", PETROL, 1010, 0.66, 49, 1.0, 5.1, NEW, 1.68) }
    car("Hyundai", "i30") { v("III 1.0 T-GDI, 2017-", PETROL, 1310, 0.67, 88, 1.0, 5.8, NEW, 1.80) }
    car("Hyundai", "Kona Electric") { v("64 kWh, 2018-2023", ELECTRIC, 1760, 0.68, 150, 0.0, 14.7, NEW, 1.80) }
    car("Hyundai", "Tucson") { v("IV 1.6 T-GDI, 2020-", PETROL, 1530, 0.84, 110, 1.6, 6.9, NEW, 1.87) }

    car("Peugeot", "208") { v("II 1.2 PureTech, 2019-", PETROL, 1170, 0.62, 74, 1.2, 5.3, NEW, 1.75) }
    car("Fiat", "500") { v("1.2, 2007-2020", PETROL, 980, 0.66, 51, 1.2, 4.9, OLD, 1.63) }
    car("Mini", "Cooper") { v("F56 1.5, 2014-2024", PETROL, 1240, 0.62, 100, 1.5, 5.9, NEW, 1.73) }
    car("Smart", "fortwo") { v("451 1.0, 2007-2014", PETROL, 830, 0.72, 52, 1.0, 4.3, OLD, 1.56) }
    car("Nissan", "Qashqai") { v("II 1.2 DIG-T, 2014-2018", PETROL, 1390, 0.78, 85, 1.2, 5.6, OLD, 1.81) }

    car("Tesla", "Model 3") {
        v("Long Range, 2019-", ELECTRIC, 1920, 0.51, 250, 0.0, 14.7, NEW, 1.85)
        v("Rear-wheel drive, 2021-", ELECTRIC, 1830, 0.51, 200, 0.0, 14.0, NEW, 1.85)
    }
    car("Tesla", "Model Y") { v("Long Range, 2021-", ELECTRIC, 2060, 0.61, 280, 0.0, 16.9, NEW, 1.92) }
}.rows
