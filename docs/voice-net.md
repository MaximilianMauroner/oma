# Voice network (experiment)

A small network that tells voices from background noise and turns only the noise down, in 24 pitch ranges. It is **off by default** and has **not been tried by a listener or on the phone** yet.

```sh
./setup.sh net on     # and: ./setup.sh net off
```

It adds no delay: the sound goes straight through, and only the loudness of each range is changed, by 12 dB at most. In pauses the normal noise reduction takes over, because the network would take a lone "s" for noise.

## What was measured

Only on a computer, with 64 noisy German recordings. Half of the voices are computer voices. None of the noise clips and, except for one speaker (Thorsten), none of the voices were used for learning. HASPI predicts how much someone with hearing loss would understand, from 0 to 1.

| | HASPI, mean of three degrees of hearing loss |
|---|---|
| Normal noise reduction | 0.43 |
| Phone mic, nothing done | 0.48 |
| Voice network | 0.52 |

A prediction is not a person: earlier gains of this kind were not noticed by listeners.

## Known problems

- **Whistling can last longer** when an earbud or the phone is moved suddenly: 6.5 % of the time instead of 2.3 % in the hardest test (mean of 16 runs).
- With it on, the feedback removal mistakes speech for feedback more often: in 8 of 16 runs instead of 4.
- Processor load on the phone and battery use have not been measured.

## What it learned from

No private recordings. Speech: [Multilingual LibriSpeech](https://www.openslr.org/94/), German part (CC BY 4.0), [VCTK 0.92](https://datashare.ed.ac.uk/handle/10283/3443) (CC BY 4.0), [Thorsten-Voice](https://www.thorsten-voice.de/) 2022.10 (CC0). Noise: [FSD50K](https://zenodo.org/records/4060432), only clips under CC0 or CC BY, and [DEMAND](https://zenodo.org/records/1227121) (CC BY 4.0). Rooms: [OpenSLR 28](https://www.openslr.org/28/) (Apache 2.0). The authors of the CC BY sounds are listed in [voice-net-sounds.txt](voice-net-sounds.txt).
