# Processo de Release

O objetivo é uma release pública reproduzível, sem artefatos locais e com
avisos de licença verificados.

## Checklist

1. **Árvore limpa**
   ```sh
   git status --short
   git diff --check
   ```
2. **Auditoria de segredos e caminhos locais**
   - Procure credenciais, tokens, keystores, `local.properties` e caminhos
     absolutos de diretórios de usuário/`C:` em arquivos versionados, além de
     termos como `PRIVATE KEY`, `password`, `secret` e `token` (correspondências
     na licença GPL, se houver, são texto legal e devem ser revisadas
     manualmente). Use `git grep` para ignorar diretórios de build não
     rastreados.
   - Confirme que `build*/`, `**/build/`, `**/.cxx/`, `.gradle/`, `.kotlin/` e
     `result*` não estão rastreados.
3. **Build e testes reprodutíveis via `nix develop`**
   ```sh
   nix develop
   scripts/verify-all.sh
   ```
   O script executa em sequência: Clang + ASan/UBSan (`ctest` + `lv2lint -E
   warn`), GCC (`ctest`), `:shared:linuxX64Test`, `:shared:allTests`,
   `:android:testDebugUnitTest` e `:android:assembleDebug`, imprimindo um resumo
   por etapa e retornando código diferente de zero se qualquer etapa falhar.
   Também pode ser invocado como `nix develop --command scripts/verify-all.sh`.
4. **Licenças**
   - `LICENSE` contém GPL-3.0.
   - `THIRD_PARTY_NOTICES.md` lista GPL-3.0-or-later (OpenStage),
     GPL-2.0-or-later (setBfree), BSD-2-Clause (libsfizz 1.2.3) e Apache-2.0
     (Oboe 1.11.2).
   - `third_party/setBfree/COPYING`, `third_party/licenses/libsfizz-BSD-2-Clause.txt`
     e `third_party/licenses/Oboe-Apache-2.0.txt` estão presentes.
   - A tela Android **Sobre e Licenças** exibe as mesmas licenças e instruções
     de acesso ao código-fonte correspondente (tag `v0.1.0` e arquivo
     `openstage-0.1.0-source.tar.gz`).
5. **Versionamento**
   - Atualize `version` em `CMakeLists.txt`/`flake.nix` e `versionName`/
     `versionCode` em `android/build.gradle.kts`.
   - Registre a versão e as mudanças neste arquivo e nas notas da release.
6. **Tag e publicação**
   - Crie uma tag anotada `v0.1.0` e publique o código-fonte correspondente à
     build distribuída (GPLv3 exige disponibilização do código-fonte):
     ```sh
     git tag -a v0.1.0 -F docs/release-notes-v0.1.0.md
     git archive --format=tar.gz --prefix=openstage-0.1.0/ \
       v0.1.0 -o openstage-0.1.0-source.tar.gz
     ```
   - Anexe o `openstage-0.1.0-source.tar.gz`, o APK
     (`android/build/outputs/apk/debug/android-debug.apk`), o bundle LV2
     (`build-clang/lv2/openstage.lv2/` ou `build-gcc/lv2/openstage.lv2/`) e os
     avisos de licença.
   - Execute e anexe as evidências de `docs/hardware-qa.md` em dispositivo
     Android real antes de anunciar a release.
7. **Notas da release**
   - Use `docs/release-notes-v0.1.0.md` como corpo da tag/release `v0.1.0`.

## Auditoria final — v0.1.0 (2026-12-24)

- [x] `LICENSE` presente e texto GPL-3.0 confere; projeto declarado como
  GPL-3.0-or-later em `README.md`, `CONTRIBUTING.md`, cabeçalhos SPDX, metadados
  LV2 e tela Android.
- [x] `THIRD_PARTY_NOTICES.md` revisado: cobre OpenStage, setBfree, libsfizz
  1.2.3 e Oboe 1.11.2, com textos completos em `third_party/setBfree/COPYING` e
  `third_party/licenses/`.
- [x] Instruções de obtenção do código-fonte correspondente ao APK e ao bundle
  LV2 conferidas em `THIRD_PARTY_NOTICES.md`, `README.md`, `RELEASES.md` e na
  tela **Sobre e Licenças**: tag `v0.1.0`, arquivo
  `openstage-0.1.0-source.tar.gz`, https://openstage.audio/ e contato
  maintainers@openstage.audio; dependências pinadas (setBfree, libsfizz 1.2.3,
  Oboe 1.11.2).
- [x] Versões consistentes em `CMakeLists.txt` (0.1.0), `flake.nix` (0.1.0) e
  `android/build.gradle.kts` (`versionName 0.1.0`, `versionCode 1`).
- [x] `git ls-files` sem `build*/`, `.cxx/`, `.gradle/`, `.kotlin/`,
  `local.properties`, keystores ou caminhos absolutos de máquina; `git grep`
  sem credenciais/segredos.
- [x] `scripts/verify-all.sh` criado; executa todas as etapas em sequência,
  reentra em `nix develop` quando necessário e imprime resumo por etapa.
- [x] Checklist de bancada Android em `docs/hardware-qa.md`.
- [ ] Evidências de bancada em dispositivo físico preenchidas/anexadas (etapa
  operacional anterior à publicação).

## Notas — v0.1.0

Notas completas para a tag `v0.1.0` em
[`docs/release-notes-v0.1.0.md`](docs/release-notes-v0.1.0.md).

Resumo: primeira release pública com motor DSP C++20 (SFZ/libsfizz, órgão
setBfree, synth PolyBLEP e rack de FX), plugin LV2, módulo Kotlin Multiplatform
com JSON `schemaVersion = 1`/MIDI Learn, app Android com Oboe/AMidi, telemetria
RT sem alocação, seleção de buffer, recuperação segura de stream, tela de
licenças e ambiente/script de verificação reproduzíveis.
