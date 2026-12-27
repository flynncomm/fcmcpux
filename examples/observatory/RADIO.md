# Solar radio observations

Signal uses [e-CALLISTO FITS observations](https://soleil.i4ds.ch/solarradio/data/2002-20yy_Callisto/).
Credit the station shown above the gain dial, the Institute for Data Science
at Fachhochschule Nordwestschweiz (FHNW), Campus Brugg/Windisch, and
Istituto Ricerche Solari (IRSOL), Locarno, Switzerland.

Christian Monstein, André Csillaghy and Arnold O. Benz (2023),
[CALLISTO Solar Spectrogram FITS files](https://doi.org/10.48322/pmwd-mk15),
International Space Weather Initiative. The [SPASE record](https://spase-metadata.org/ISWI/NumericalData/Callisto/FAS/PT0.25S.html)
describes the instrument, data access and units. The network's
[data page](https://www.e-callisto.org/Data/data.html) gives a publication
reference, requests contact with the station host before use and sets out
the PI's review and co-authorship requests for publications. Consult it
before using the observations in your own work.

## Which observation is on screen?

**Recent** reads the UTC day's directory, including the previous day
around midnight. It considers these station and receiver codes:

| Archive identifier | Site |
| --- | --- |
| NZ-WAIRAKEI-DLR 02 | Wairakei, New Zealand |
| TAIWAN-NCU 59 | Taiwan |
| INDIA-OOTY 01 | Ooty, India |
| EGYPT-SpaceAgency 01 | Egypt |
| HUMAIN 59 | Humain, Belgium |
| BIR 01 | Birr Castle, Ireland |
| MEXICO-FCFM-UNACH 62 | Chiapas, Mexico |
| MEXART 59 | Mexico |

Files must have started 15 to 75 minutes ago, within a station-specific
window around local noon. The adapters rank the latest file from each
station by quarter hour, then proximity to local noon, trying up to three
stations per directory. These windows favor daylight; they cannot verify
antenna pointing or exclude terrestrial sources. The selected receiver
and frequency range can change on refresh. Signal displays one file at a
time and never joins samples across receivers or playback loops.

**Burst 2024** reads
[BIR_20240518_104500_01.fit.gz](https://soleil.i4ds.ch/solarradio/data/2002-20yy_Callisto/2024/05/18/BIR_20240518_104500_01.fit.gz).
The Type III identification and minute-resolution interval come from
[C. Monstein's May 2024 e-CALLISTO burst list](https://soleil.i4ds.ch/solarradio/data/BurstLists/2010-yyyy_Monstein/2024/e-CALLISTO_2024_05.txt),
entry `20240518 10:50-10:53 III`, which lists BIR among the observing
stations. The surrounding minutes provide context.

The APK and display kit include the readers and this notice. The observations
are downloaded on demand over HTTPS. Requests contain no observer coordinates.
The results stay in memory during the activity or Studio session. A failed
request can retry after one minute. The archive needs only one successful
download per session. Studio recordings include normalized observations.

## Reading the counts

- The readers accept solar images of 200 channels, 3,480–3,600 sweeps at
  0.25 s intervals, unsigned 8-bit pixels and `BUNIT='digits'`. They check
  the station and start UTC against the filename, validate the TIME vector
  and use the FREQUENCY vector in the FITS binary table. Channel centers
  are rounded to the nearest kHz. Programming can be uneven. The plots leave
  gaps wider than three times the mean channel spacing. When several
  channels share a pixel in 2D, its color shows their largest excess.
  A touch snaps to the nearest retained channel. The arrows step through
  individual channels even when their frequencies are too close to resolve.
- The lowest eight rows can contain six sweep counters, the receiver gain
  and a broadband average, even when they have unique frequency labels
  ([CALLISTO Software Setup Guide, §E.11](https://www.e-callisto.org/Software/CALLISTOSoftwareSetup.pdf)).
  Both readers conservatively exclude these rows and all copies of repeated
  frequencies. This leaves at most 192 distinct channels per file.
- A value of 0 or 255 is treated conservatively as missing or clipped.
  Each complete three-second interval retains the maximum of
  twelve sweeps and the first sweep index reaching that maximum. Any
  missing or clipped sample leaves a gap for that interval and channel.
  Partial final intervals and channels with no usable intervals are dropped.
- UTC comes from `DATE-OBS`, `TIME-OBS` and the sweep offset. It is shown
  to the second. Different channels in one row can peak at different times.
  **Gap** shows the start of the interval and disables the X-ray comparison.
- The baseline is the lower median of valid counts for that channel over
  the complete intervals in the file. **Change** is signed. Height and color
  clip negative changes to zero. At 1× gain the scale tops out at +24 counts
  for Recent and +80 for the Birr example. Increasing gain lowers that ceiling
  without changing measured values. Counts have no absolute flux or dB scale.
- The overview averages positive changes, counting zero and negative changes
  as zero and excluding gaps. At least half the retained channels must
  report. **Peak** chooses the largest such mean and then the channel with
  the largest change at that time. Narrowband interference, local noise and
  receiver changes can all be prominent. Use the instrument records and
  independent stations when investigating an event.
