# Loid-Tune

Efeito vocal VST3 (Windows) de voz sintética: afina na escala escolhida e ressintetiza as vogais. Sem MIDI. Versão 0.2.

## Como gerar o plugin
1. Envie todos estes arquivos para um repositório no GitHub.
2. Abra a aba **Actions** e espere o "Compilar Loid-Tune" ficar verde.
3. Clique na execução e baixe **Loid-Tune-VST3-Windows** (no fim da página).
4. Extraia e copie a pasta `Loid-Tune.vst3` para `C:\Program Files\Common Files\VST3`.
5. No FL Studio: Options > Manage plugins > Find installed plugins. Coloque o Loid-Tune num slot do Mixer.

## Como usar
Escolha um preset, depois **Key** e **Scale** da música. Use uma voz sozinha, sem eco nem instrumental.

## Novidades da 0.2
- Muito menos ruído: o detector não pula mais de oitava, as vogais não "tremem" e respiros/consoantes não viram chiado sintético.
- Controles novos na engrenagem (em 0 o som é o clássico): **Flex Tune**, **Natural Vib.** (mantém seu vibrato), **Portamento**, **Vib. Speed**, **Tension** e **Breath**.
- 5 presets novos em **NEW VOICES**.

## Testes
`cmake -B build && cmake --build build && ctest --test-dir build` confere afinação, ruído, saltos de oitava, ataque e os controles novos.

## Limites desta versão
- Não soa igual a um banco de voz Vocaloid: é processamento (DSP), sem inteligência artificial.
- Latência de cerca de 23 a 46 ms (o FL compensa na reprodução; no monitoramento pode ser percebida).
- Saída em mono nos dois canais. Sem de-esser dedicado.
- "Correction" e "Transition" são um controle só; "Gender" é feito pelo Formant.
- Ajustado com medições em vozes reais e artificiais; a avaliação final é o ouvido no FL Studio.

## Referências estudadas
Ideias (sem copiar código): candidatos e continuidade no estilo pYIN/CREPE para o tom; TANDEM-STRAIGHT para o envelope; Autotalent, SnapTune, OpenUtau e SPORE para os controles (flex, vibrato, portamento, tensão, ar).

## Licenças
Usa o [JUCE](https://juce.com) (AGPLv3 ou licença comercial): para distribuir o plugin, siga uma delas. "Vocaloid" é marca da Yamaha; este projeto não tem vínculo com ela.
