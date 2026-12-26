# Loid-Tune

Efeito vocal VST3 (Windows) de voz sintética: afina na escala escolhida e **canta de novo a sua voz** como um sintetizador de canto. Sem MIDI. Versão 1.0.

## Como gerar o plugin
1. Envie os arquivos para o repositório no GitHub (mantendo as pastas `Source` e `tests`).
2. Abra a aba **Actions** e espere o "Compilar Loid-Tune" ficar verde.
3. Clique na execução e baixe **Loid-Tune-VST3-Windows** (no fim da página).
4. Extraia e copie a pasta `Loid-Tune.vst3` para `C:\Program Files\Common Files\VST3`.
5. No FL Studio: Options > Manage plugins > Find installed plugins. Coloque o Loid-Tune num slot do Mixer.

## Como usar
São 10 presets. Na engrenagem, **STEREO** processa os canais esquerdo e direito separados (usa o dobro de CPU); desligado, a saída é mono.
Escolha um preset, depois **Key** e **Scale** da música. Use uma voz sozinha, sem eco nem instrumental.
- **Retune** baixo e **Portamento** 0: efeito robótico (afinação em degrau).
- **Portamento** 40 a 90 ms: transições em curva, como num Vocaloid.
- **Consonant Clarity**: quanto dos agudos originais das consoantes entra (letra mais clara).
- **Expression**: quanto do ar, do drive e da intensidade da sua voz continua na voz sintética.

## Como funciona (1.0)
1. Detector de tom (YIN com probabilidades e caminho estável) com proteção contra pulo de oitava.
2. Escolha de nota com rastreador de vibrato; troca de nota em curva com leve overshoot; vibrato sintético atrasado.
3. Análise estilo WORLD: formato das vogais (CheapTrick) e ar por faixa de frequência (D4C).
4. Ressíntese: um pulso de fase mínima por período na nota certa + ruído contínuo para ar e consoantes.
A sua voz original não passa pelo efeito (a não ser os agudos das consoantes, e o que o Mix deixar).

## Medidas (0.2 → 1.0, em cerca de 140 s de gravações reais de vários cantores)
| | 0.2 | 1.0 |
|---|---|---|
| Erro de oitava | 0,11% | 0,09% |
| Quadros em que o efeito falha no meio de uma nota | 4 | 0 |
| Nota escolhida igual à melodia cantada | 74% | 80% |
| Diferença do formato das vogais (menor = melhor pronúncia e timbre) | 2,8 dB | 1,3 dB |
| Diferença de volume para a entrada | 0,5 dB | 0,2 dB |
| Nota sustentada a até 10 cents, medida no áudio (biblioteca WORLD: 91,5%) | 100% | 96% |

A 0.2 gerava harmônicos puros (afinação "de laboratório", som de sintetizador); a 1.0 mantém variações naturais da voz.

## Testes
`cmake -B build && cmake --build build && ctest --test-dir build` mede o áudio: afinação em várias taxas, oitava, drive, sussurro, ataque, volume, presets e alocação de memória no áudio.

## Limites
- Não soa igual a um banco de voz Vocaloid: é processamento (DSP), sem inteligência artificial.
- Latência de cerca de 32 ms (o FL compensa na reprodução; no monitoramento pode ser percebida).
- Saída em mono por padrão (STEREO na engrenagem muda isso). Usa cerca de 1,6x mais CPU que a 0.2.
- Drive que já começa junto com a nota pode ser lido uma oitava abaixo.
- Um salto de oitava sem pausa, em algumas vogais, pode levar até 1 s para ser seguido (proteção contra o drive).

## Licença
AGPL-3.0 (arquivo `LICENSE`): quem distribuir o plugin precisa oferecer o código-fonte. Créditos em `THIRD_PARTY_NOTICES.md`. "Vocaloid" é marca da Yamaha; este projeto não tem vínculo com ela.
