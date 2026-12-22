# Verificacao C6L v0.2.3 - retransmissao por 6 horas

Data: 20 de dezembro de 2026. Base Meshtastic 2.7.26, commit `54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb`.

A validade GEN/EXP e conferida somente ao receber cada mensagem. A retransmissao local usa um prazo independente de 21.600.000 ms desde a ultima mensagem aceita. O prazo renova somente apos todas as verificacoes e gravacao da sequencia. Cada rodada usa o instante do snapshot correspondente.

Validacao:
- 27 testes Python aprovados, incluindo publicador, sincronizacao de hora e atualizador.
- Quatro executaveis C++ com AddressSanitizer e UndefinedBehaviorSanitizer: protocolo original, protocolo de hora, boot do modulo real com hardware simulado e novo teste de retencao.
- O teste de retencao confirma transmissao apos os 5 minutos do EXP, permissao ate 6h menos 1ms, bloqueio em exatamente 6h, renovacao por novo pacote valido, nao renovacao por pacote expirado/repetido, retomada apos bloqueio e rollover de millis.
- LeakSanitizer desativado no executor; demais sanitizers ativos.
- Compilacao e verificacao da imagem: sucesso, conforme abaixo.

O painel fisico ainda precisa ser testado nesta versao. A espera de 6 horas foi simulada por avanco do relogio nos testes, e nao por um ensaio fisico de 6 horas. Ao parar o radio, o painel pode continuar mostrando seus ultimos numeros. A versao nao restaura dados antigos apos reiniciar; solicita hora e dados novos pela malha.

A revisao automatica interrompeu a primeira tentativa de compilacao por possivel telemetria do PlatformIO. A retomada usa a opcao oficial `PLATFORMIO_SETTING_ENABLE_TELEMETRY=no`; foi verificado que `app.get_setting("enable_telemetry")` retorna False. A coleta nao e necessaria para compilar o firmware.

## Imagem final

- PlatformIO `m5stack-unitc6l-jackpot`: SUCCESS, telemetria desativada.
- Aplicacao: 1962608 bytes.
- RAM:   [===       ]  32.3% (used 105928 bytes from 327680 bytes)
- Flash: [===       ]  29.2% (used 1913238 bytes from 6553600 bytes)
- esptool image_info: checksum e hash internos validos.
- Atualizador: somente aplicacao em 0x10000, NVS preservada.
- SHA256: `855c1fd503ada823e964f49dd4f9d62b8a61a03ec02a78e67bdd00c624f57090`.

## Publicador v0.2.4 - 21 de dezembro de 2026

Removida a espera obrigatoria por clock.synchronize antes de cada envio. Pedidos e respostas de hora operam em background; novos pedidos sao limitados a 180 segundos e cessam apos confirmacao. O envio de jackpots permanece habilitado, com API valida, mesmo sem ACK de hora. Erros CLOCK_UNSET/CLOCK_BEHIND solicitam ajuda em paralelo. O receptor, sua criptografia, GEN/EXP, SEQ e retencao de seis horas nao foram alterados.

30 testes Python aprovados, incluindo dois envios seguidos sem qualquer confirmacao de hora, relatorio da ponte com e sem ACK de entrega, repeticao de ciclo apos falha, pedido de hora nao bloqueante, limitacao das tentativas, CLOCK_UNSET e API bloqueada. Nenhuma recompilacao ou gravacao de firmware foi necessaria. Validacao fisica da nova versao do publicador permanece pendente.
