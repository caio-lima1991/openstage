# Checklist de QA de Hardware — Android (v0.1.0)

Este roteiro cobre a validação que o ambiente automatizado não consegue
exercer: saída de áudio real, hotplug de MIDI USB, troca de instrumento SFZ e
pressão de tempo real em um dispositivo Android físico. Execute-o antes de
publicar os binários da release e anexe as evidências (tabela preenchida e
trechos de `logcat`) ao registro da release.

## 1. Preparação da bancada

**Requisitos mínimos**

- Dispositivo Android real com API 29+ (`minSdk = 29`), ABI `arm64-v8a`,
  saída de áudio de baixa latência funcionando (alto-falante, P2 ou USB).
- Cabo OTG + interface ou teclado controlador MIDI USB (para o teste de
  desconexão). BLE MIDI é opcional.
- Pelo menos dois instrumentos SFZ válidos (com samples) e, se possível, um
  SFZ inválido ou com samples ausentes para o teste de erro.
- Build de verificação gerada com `./gradlew :android:assembleDebug`
  (`android/build/outputs/apk/debug/android-debug.apk`).

**Instalação e logs**

```sh
adb install -r android/build/outputs/apk/debug/android-debug.apk
adb logcat -c
adb logcat -s OpenStageAudio AndroidRuntime
```

**Registro obrigatório no início da sessão**

- Modelo do dispositivo, versão do Android, build/fingerprint.
- Saída de áudio usada (alto-falante/P2/USB) e sample rate efetivo.
- Build instalada (commit/tag `v0.1.0`, `versionCode` 1).
- Instrumentos SFZ usados (nome e tamanho aproximado).

## 2. Leitura da telemetria

A barra de status do app atualiza a cada 500 ms enquanto o áudio está rodando:

```text
SR <sampleRate> Hz · burst <framesPerBurst> · xruns <xRunCount> ·
<audioApi>/<sharingMode> · cb <callbackCount> ·
last <lastCallbackUs> µs · max <maxCallbackUs> µs
```

Campos e semântica:

- `cb` (`callbackCount`): número acumulado de callbacks de áudio desde a
  criação do motor. Deve crescer continuamente durante a reprodução.
- `last` / `max` (`lastCallbackUs` / `maxCallbackUs`): duração do último
  callback e o máximo observado, em microssegundos, medidos dentro de
  `onAudioReady()`.
- `xruns` (`xRunCount`): xruns acumulados dos streams Oboe (inclui o stream
  anterior quando há troca de buffer/reabertura).
- `SR`, `burst`, API (`AAudio`/`OpenSLES`) e modo de compartilhamento
  (`Exclusive`/`Shared`) vêm do stream ativo.

**Importante:** `callbackCount`, `maxCallbackUs` e `xrunCount` são acumulados
desde a criação do motor ou desde o início do stream. Para medir um cenário
isolado, reinicie o app (novo motor) ou registre os valores antes/depois e
trabalhe com deltas. O `bufferFrames` exibido na seleção é o tamanho solicitado
(`Auto` = 0).

Orçamento de tempo por callback a 48 kHz (referência para comparar com
`maxCallbackUs`):

| Buffer/callback | Período aproximado | Orçamento em µs |
| --- | --- | --- |
| 128 frames | 2,67 ms | ~2667 µs |
| 256 frames | 5,33 ms | ~5333 µs |
| 512 frames | 10,67 ms | ~10667 µs |

Em `Auto`, use `burst` (e o tamanho efetivo reportado pela API/Oboe) como
referência. `maxCallbackUs` deve permanecer abaixo do período do callback, sem
tendência de crescimento de `xruns` após o aquecimento.

## 3. Teste: troca de buffer (Auto / 128 / 256 / 512)

**Objetivo:** confirmar que a reconstrução do stream Oboe aplica o novo tamanho
sem notas presas, travamento ou degradação de telemetria.

**Passos**

1. Inicie o áudio e toque um acorde sustentado (ou uma sequência rápida) em um
   dos slots (Piano, Organ ou Synth).
2. Selecione **Auto** e aguarde ~2 s.
3. Com o som ainda ativo, alterne **128 → 256 → 512 → Auto**, aguardando ~2 s
   entre cada seleção. Repita o ciclo duas vezes.
4. Em cada configuração, observe `SR`, `burst`, `Buffer`, `cb`, `last`, `max`,
   `xruns`, API e modo de compartilhamento.
5. Solte e toque novamente notas após cada troca. Verifique se não há notas
   presas ou som fantasma.
6. Para medir `maxCallbackUs` de forma isolada por configuração, encerre e
   reabra o app com a configuração desejada e repita uma execução curta.

**Critérios de aprovação**

- A seleção exibida muda para a opção escolhida; o app não mostra
  `Falha ao alterar buffer` nem fecha.
- `callbackCount` continua avançando depois de cada troca.
- `xruns` não cresce de forma contínua após o aquecimento (anote o delta por
  configuração).
- Nenhuma nota fica presa após a troca; o áudio continua reproduzindo.
- `maxCallbackUs` fica abaixo do orçamento da tabela para cada configuração.

**Registro (preencher por configuração)**

| Buffer | SR | burst | API/sharing | cb (delta) | last µs | max µs | xruns (delta) | Resultado |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Auto | | | | | | | | |
| 128 | | | | | | | | |
| 256 | | | | | | | | |
| 512 | | | | | | | | |

## 4. Teste: desconexão de cabo USB MIDI durante execução

**Objetivo:** validar o desligamento do poller AMidi e a reabertura do
dispositivo sem bloquear o callback de áudio.

**Passos**

1. Conecte o teclado/interface MIDI USB. Confirme na barra de status um
   dispositivo listado como `MIDI: USB <nome>`.
2. Inicie o áudio e toque notas pelo teclado USB; mantenha um acorde pressionado
   durante a desconexão (se o controlador permitir).
3. Desconecte fisicamente o cabo USB/OTG com o áudio rodando.
4. Observe a barra de status, `logcat` e a resposta do app por ~10 s.
5. Toque **Panic CC123** (ver seção 6) e confirme que o áudio silencia.
6. Reconecte o cabo USB e aguarde ~2–5 s. Repita a reprodução de notas.
7. Repita o ciclo desconectar/reconectar 3 vezes, incluindo uma desconexão
   durante a execução de um acorde.

**Critérios de aprovação**

- O app não fecha, não ANR e não há deadlock/erro fatal no `logcat`.
- O dispositivo some da lista e a barra volta a indicar
  `MIDI: aguardando dispositivo (USB/BLE/Virtual)` (ou mensagem de erro
  coerente) sem travar o áudio.
- O áudio continua rodando (`callbackCount` avança) durante a desconexão.
- Após o Panic não restam notas presas; ao reconectar, as notas voltam a
  funcionar e o dispositivo aparece uma única vez (sem poller duplicado).

**Registro**

| Ciclo | Desconectado em uso? | Áudio continuou? | Apareceu ao reconectar? | Notas presas? | Resultado |
| --- | --- | --- | --- | --- | --- |
| 1 | | | | | |
| 2 | | | | | |
| 3 | | | | | |

## 5. Teste: hot-swap de SFZ

**Objetivo:** garantir que a troca de instrumento no slot Piano ocorre na
thread de trabalho e publica a nova instância no limite de bloco, sem destruir
o objeto no callback de áudio.

**Passos**

1. Importe dois instrumentos SFZ (preferencialmente um leve e outro com mais
   samples/regiões) pela seção **Instrumento SFZ (slot Piano)**.
2. Carregue o primeiro, inicie o áudio e toque um acorde/arpejo sustentado.
3. Com notas ainda soando, selecione o segundo SFZ no dropdown. Observe o aviso
   `Carregando ...` e aguarde a conclusão.
4. Toque notas novas no segundo instrumento e repita a troca de volta ao
   primeiro, alternando pelo menos 10 vezes, incluindo trocas durante notas
   sustentadas.
5. Monitore `cb`, `last`, `max`, `xruns` e o `logcat` durante as trocas.
6. Se disponível, importe/selecione um SFZ inválido ou com samples ausentes e
   confirme a mensagem de erro sem queda do app.

**Critérios de aprovação**

- O carregamento não bloqueia a UI nem o áudio; `callbackCount` continua
  avançando durante a carga.
- Não há crash, corrupção de áudio, silêncio permanente nem notas presas após a
  troca.
- O novo instrumento passa a responder às notas; o nome/caminho carregado é
  atualizado na interface.
- Após 10 trocas, `xruns` permanece estável e `maxCallbackUs` continua dentro do
  orçamento.
- Um SFZ inválido exibe erro explícito e o app permanece operacional.

**Registro**

| Troca | SFZ de origem → destino | Carga ok? | cb avançou? | xruns (delta) | max µs | Resultado |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | | | | | | |
| 2 | | | | | | |
| ... | | | | | | |
| 10 | | | | | | |

## 6. Teste: Panic CC123

**Objetivo:** confirmar que o botão **Panic CC123** silencia todos os slots e
limpa notas presas em todos os canais.

**Passos**

1. Com o áudio rodando, ative Piano (SFZ), Organ e Synth (layer ou split) e
   sustente um acorde em cada slot, inclusive com pedal de sustain (CC64) se o
   controlador tiver.
2. Pressione **Panic CC123** na barra de status.
3. Verifique o silenciamento imediato e a mensagem
   `Panic: CC120/CC123 enviado.`.
4. Solte as teclas, toque novas notas e repita o Panic mais duas vezes.
5. Repita com o teclado USB desconectado (após a seção 4) e com notas sustentadas
   apenas pelo motor.
6. Opcionalmente, confirme no `logcat`/MIDI monitor que o app envia CC123
   (All Notes Off) e CC120 (All Sound Off) nos 16 canais.

**Critérios de aprovação**

- O som é cortado imediatamente em todos os slots, sem cauda de nota presa.
- A mensagem de status é exibida e o botão pode ser acionado repetidamente sem
  erro.
- O áudio continua rodando após o Panic e novas notas funcionam normalmente.
- Panic funciona mesmo sem dispositivo MIDI conectado.

**Registro**

| Cenário | Silenciou? | Mensagem exibida? | Novas notas ok? | Resultado |
| --- | --- | --- | --- | --- |
| Piano + Organ + Synth | | | | |
| Com sustain CC64 | | | | |
| USB desconectado | | | | |

## 7. Teste: telemetria em execução prolongada

**Objetivo:** coletar uma linha de base objetiva de `callbackCount`,
`maxCallbackUs` e `xrunCount` para cada configuração de buffer.

**Passos**

1. Reinicie o app para zerar os contadores do motor.
2. Escolha a configuração de buffer, inicie o áudio e toque uma passagem
   representativa (acordes/arpejos com os três slots e FX habilitados) por pelo
   menos 60 s.
3. Anote `t0`, `callbackCount`, `lastCallbackUs`, `maxCallbackUs` e `xrunCount`
   no início e no fim do intervalo.
4. Calcule `callbacks/s = ΔcallbackCount / Δt` e compare com
   `sampleRate / callbackFrames` (ex.: 48000/128 ≈ 375 cb/s; 48000/256 ≈ 187,5;
   48000/512 ≈ 93,75). Pequenas variações são aceitáveis; quedas persistentes
   indicam stream parado ou reaberto.
5. Repita para **Auto**, **128**, **256** e **512**.
6. Registre também a API/modo (`AAudio/Exclusive` é o caminho esperado quando o
   dispositivo suporta; `Shared`/`OpenSLES` são fallbacks aceitáveis).

**Critérios de aprovação**

- `callbackCount` cresce de forma consistente com o período do callback.
- `maxCallbackUs` permanece abaixo do período do buffer/callback durante toda a
  janela, sem picos recorrentes acima do orçamento.
- `xrunCount` não cresce após o aquecimento (ideal: delta 0 na janela de 60 s).
- `lastCallbackUs` permanece dentro do orçamento e a UI continua responsiva.

**Registro (janela de 60 s por configuração)**

| Buffer | API/sharing | Δt (s) | Δcb | cb/s | max µs | Δxruns | Resultado |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Auto | | | | | | | |
| 128 | | | | | | | |
| 256 | | | | | | | |
| 512 | | | | | | | |

## 8. Critério de fechamento

Considere a bancada aprovada somente quando todos os cenários acima tiverem
resultado **PASS**, sem crash/ANR, sem notas presas e com as tabelas de
evidência preenchidas. Qualquer falha em troca de buffer, hotplug USB MIDI,
hot-swap de SFZ, Panic ou crescimento de xruns deve ser registrada como
bloqueador da release `v0.1.0` até correção ou decisão explícita do mantenedor.
