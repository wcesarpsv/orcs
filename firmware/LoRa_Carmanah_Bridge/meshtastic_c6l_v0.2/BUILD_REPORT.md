# Verificacao da ponte C6L v0.2.2

Atualizacao de 20 de dezembro de 2026, sobre o Meshtastic 2.7.26, commit `54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb`.

O C6L agora solicita UTC por mensagens diretas Meshtastic PKI. Um desafio aleatorio gerado neste boot, limitado a 60 segundos e consumido na primeira resposta valida, vincula a resposta a um pedido atual. A ponte confere os IDs, a chave vinculada, a criptografia PKI e a origem por radio antes de ajustar o RTC. O publicador confirma a resposta da ponte antes de consultar e enviar um novo jackpot. O servico continua escutando durante os intervalos e quando a API impede o envio de valores.

## Validacao em software

- 27 testes Python aprovados: diagnosticos, atualizador, autenticacao das mensagens de hora, resposta com UTC atual, rejeicao de ACK antigo/nao solicitado, pedido recebido em espera e fluxo integrado sincronizar -> buscar API -> transmitir jackpot -> confirmar ponte.
- Teste C++ do protocolo original aprovado: pacote real, GEN/EXP/SEQ, limites, overflow e quadro Carmanah de referencia.
- Teste C++ do protocolo de hora aprovado: nonce exato, formato estrito, limites numericos, campos adicionais, truncamento e byte nulo.
- Teste C++ compilando o modulo real com hardware substituido aprovado: boot sem relogio, pedido automatico, chave incorreta, resposta expirada, consumo de resposta, persistencia de identidade/sequencia apos cold boot, rollover de millis e inicio do radio Carmanah somente apos sincronizacao e jackpot novo.
- Os tres executaveis C++ usaram AddressSanitizer e UndefinedBehaviorSanitizer. LeakSanitizer foi desativado no executor.
- Formato do C++ de producao ajustado com clang-format e a configuracao do firmware base.

A validacao no C6L e no painel fisicos permanece pendente. Os testes com substituicao de hardware nao medem alcance, atraso LoRa, interferencia ou coexistencia dos radios.

## Limites operacionais

O notebook precisa ficar acordado e com data/hora corretas; o Heltec deve estar conectado a ele. O C6L remoto precisa de um caminho LoRa nos dois sentidos. A hora transmitida tem incerteza do atraso da rede. GEN/EXP, TTL de cinco minutos, sequencia persistida e bloqueio da API continuam ativos. A primeira vinculacao segue a politica de confianca no primeiro uso da versao anterior; a atualizacao preserva a chave TH01 ja vinculada.

O programa reconecta ao Heltec quando detecta perda da conexao e mantem o servico de hora ativo no modo loop. `testar_painel.cmd` encerra apos um teste; `iniciar_loop.cmd` permanece em execucao.

`RADIO_TX_OK` confirma tres callbacks de transmissao do driver; a observacao do painel confirma os valores realmente aplicados.

## Compilacao e imagem

- PlatformIO `m5stack-unitc6l-jackpot`: sucesso.
- Imagem da aplicacao: 1962624 bytes.
- RAM:   [===       ]  32.3% (used 105928 bytes from 327680 bytes)
- Flash: [===       ]  29.2% (used 1913246 bytes from 6553600 bytes)
- esptool image_info: checksum e SHA256 validos; ESP32-C6.
- Atualizacao somente da aplicacao em `0x10000`, com verificacao SHA256 antes de gravar.
- Os avisos da compilacao sao de dependencias do firmware base (ADC legado, redefinicoes NimBLE e deprecacoes).
- SHA256 da aplicacao: `bfeb5e0865c0e931b0ff63742b56b9f4c2289abbaee3ac0863085c28f6bed43e`.
