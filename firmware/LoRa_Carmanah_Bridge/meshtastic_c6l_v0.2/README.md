# Atualizacao v0.2.2: sincronizacao de hora por Meshtastic

Consulte `LEIA_PRIMEIRO.txt` para instalar o pacote de Windows. Atualize o C6L com `atualizar_c6l.cmd` e use `iniciar_loop.cmd` no notebook. O Heltec permanece com o firmware atual.

A ponte exige uma sincronizacao autenticada com o publicador em cada boot, antes de aceitar jackpots. O C6L vinculado tenta obter UTC apos 15 segundos e repete a cada 90 segundos enquanto nao houver confirmacao. O programa do notebook mantem a conexao com TH01 aberta no modo loop, responde aos pedidos inclusive quando a API bloqueia jackpots e antecipa o envio quando detecta nova sincronizacao.

Protocolo: `JPT1;GET` provoca um desafio `JPT1;NONCE=<32 hex>`. O notebook responde `JPT1;NONCE=<mesmo>;UTC=<unix>`. A ponte aceita apenas a identidade TH01 vinculada, via radio PKI, dentro de 60 segundos, consome o desafio, ajusta o RTC e retorna `JPT1ACK;NONCE=<mesmo>;UTC=<unix>`. Primeira vinculacao usa a mesma politica de confianca no primeiro uso da versao anterior. GEN/EXP/SEQ dos jackpots permanecem obrigatorios. Nao se restaura uma hora velha da flash como se fosse a hora atual. O UTC recebido tem a incerteza do atraso da rede LoRa; nao e sincronizacao de precisao.

No publicador, a chave TM01 e fixada para a sessao a partir do cadastro local do Heltec. Somente respostas PKI desse dispositivo e dessa chave, sem MQTT, sao aceitas. O notebook deve ter o relogio correto e ficar acordado. O C6L remoto requer cobertura LoRa bidirecional; nao requer Wi-Fi nem Bluetooth. `testar_painel.cmd` e um envio unico; somente `iniciar_loop.cmd` mantem o servico ativo depois do envio.

Se o C6L estiver sem cobertura, a tela fica `SYNC CLOCK` e nenhum jackpot e aceito. Um bloqueio da API continua impedindo a transmissao de jackpots, sem interromper o servico de hora. Aguarde `C6L CLOCK SYNC CONFIRMED` e `C6L BRIDGE CONFIRMED`; o painel fisico precisa ser conferido separadamente.

Os detalhes abaixo descrevem a base v0.2.1. Onde houver instrucoes de `--set-time`, a sincronizacao automatica acima substitui esse procedimento na v0.2.2.

---

# C6L Meshtastic para Carmanah — ponte de teste v0.2.1

A versão 0.2.1 acrescenta diagnóstico por mensagem direta e mantém os motivos de rejeição visíveis no display. O notebook mostra `C6L REJECTED JACKPOT` com o código, o horário do C6L, a geração e o vencimento do pacote. O diagnóstico usa o ID do pacote enviado para correlacionar a resposta. As validações de validade, sequência e criptografia permanecem ativas.

| Código | Significado |
|---|---|
| `FORMAT` | O conteúdo não corresponde ao formato JP1, com tamanho e bytes finais para investigação |
| `CLOCK_UNSET` | O C6L está sem horário válido |
| `CLOCK_BEHIND` | O horário de geração está mais de 30 segundos à frente do C6L |
| `INVALID_TTL` | O intervalo entre geração e vencimento está inválido |
| `EXPIRED` | O vencimento já foi atingido no relógio do C6L |
| `REPLAY` | A sequência já foi recebida ou é anterior à última persistida |
| `KEY_NVS_REJECT` | A chave diverge do vínculo ou não foi possível persistir o estado |
| `BRIDGE_FAULT` | A ponte está em estado de falha |

O diagnóstico geral anterior não permitia distinguir esses casos. Uma hipótese de relógio atrasado foi testada, mas o usuário ainda não confirmou a causa. Esta versão fornece os dados necessários para concluir a investigação, sem assumir que a transmissão ao painel já foi resolvida.

Esta ponte recebe os pacotes `JP1` do Heltec TH01 pelo Meshtastic e transmite os três valores ao Carmanah em IEEE 802.15.4, canal 12 e PAN `0x3332`. O LoRa continua sendo gerenciado pelo Meshtastic. O código dos quadros Carmanah foi reaproveitado da versão de rádio direto que funcionou no painel.

O firmware se baseia no Meshtastic 2.7.26, commit `54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb`, com o alvo `m5stack-unitc6l-jackpot`. O pacote de software ESP32-C6 dessa versão inclui IEEE 802.15.4 e coexistência de rádio. O funcionamento simultâneo com Bluetooth e com o painel ainda exige teste nos aparelhos físicos.

## Instalação no C6L TM01

Extraia todos os arquivos do ZIP de teste para a mesma pasta. Feche o instalador web, o Monitor Serial e outros programas que estejam usando a porta USB do C6L. Mantenha as antenas conectadas.

Execute `atualizar_c6l.cmd` e informe a porta atual do C6L, inicialmente COM36. O script verifica o SHA-256 da imagem e usa o esptool com alvo explícito ESP32-C6 para atualizar somente a aplicação em `0x10000`. As chaves Meshtastic, o nome TM01, os canais e as configurações ficam nas outras partições e são preservados. O procedimento segue o mesmo endereço de atualização do script oficial `device-update` dessa versão. Use esta imagem apenas no M5Stack Unit C6L com o Meshtastic 2.7.26 já instalado conforme o teste anterior.

Se a porta não conectar automaticamente, use o botão lateral de reset conforme o procedimento de gravação do C6L e tente novamente. Nenhum dos scripts realiza apagamento completo da flash.

Após reiniciar, conecte o aplicativo ao TM01 por Bluetooth para sincronizar o relógio. O display da ponte mostra `SET CLOCK` enquanto não houver horário válido. Dê toques curtos no botão frontal para alternar até a página com os valores `JP` e os contadores `OK` e `E`.

## Teste do painel

1. Ligue o Carmanah usado no teste anterior.
2. Deixe o C6L próximo ao painel e mantenha a conexão Bluetooth com o aplicativo durante o primeiro teste.
3. Deixe o Heltec TH01 ligado no Wi-Fi de casa em `192.168.2.81`.
4. Desconecte o aplicativo do TH01 para liberar a conexão TCP do notebook.
5. Execute `testar_painel.cmd` no notebook. Ele consulta a API real, envia um pacote atual pelo Heltec e espera até dois minutos pela resposta da ponte.
6. Confira os três números no painel físico.

O pacote `JP1ACK;...;STATE=RADIO_TX_OK` é enviado pelo C6L após uma rodada de três transmissões concluídas com sucesso pelo driver IEEE 802.15.4. Essa resposta confirma a conclusão das transmissões locais. A tela física do Carmanah confirma que os valores foram aplicados.

Para manter a atualização em execução, use o comando abaixo dentro da pasta extraída. O notebook precisa permanecer ligado e o processo aberto. Ctrl+C encerra o envio.

```powershell
.\.venv\Scripts\python.exe sender_panel.py --loop
```

Cada atualização consulta dados novos da API. O intervalo do envio contínuo é de quatro minutos. Em caso de erro ou dados vencidos, o programa registra a falha e não usa uma cópia antiga.

## Validação dos pacotes

| Verificação | Comportamento |
|---|---|
| Remetente | Aceita somente TH01, `!92560428` |
| Destino e aparelho | Exige TM01, `!f115b064` |
| Criptografia | Exige mensagem direta PKI descriptografada pelo Meshtastic |
| Origem MQTT | Rejeita pacotes marcados como vindos de MQTT |
| Chave TH01 | Grava a chave do primeiro jackpot válido e exige a mesma nos próximos |
| Sequência | Grava em NVS e rejeita repetição ou regressão após reinicializar |
| Horário | Exige relógio inicializado e validade `GEN/EXP` de até cinco minutos |
| Valores | Lotto Max e Gold Ball de 1 a 200, Maxmillions de 0 a 200 |

O primeiro vínculo de chave é de confiança no primeiro uso, limitado ao Node ID esperado. Ele não constitui uma verificação independente da identidade antes do primeiro pacote. Se a chave do TH01 for regenerada, a ponte rejeitará os novos pacotes até reprovisionar o vínculo. A atualização normal da aplicação mantém a identidade.

## Transmissão Carmanah

Enquanto o pacote atual estiver válido, a ponte envia uma rodada com os três quadros a cada cinco segundos, espaçados em pelo menos 1,5 segundo. Os dados da rodada são uma cópia consistente do mesmo pacote. São usados os cabeçalhos, comprimentos, checksum e endereços da versão anterior.

Quando `EXP` vencer, o relógio deixar de ser válido ou passar o limite local de cinco minutos sem atualização, a ponte para de transmitir. O painel pode continuar mostrando os últimos valores porque a interrupção dos envios não apaga o display dele. Um quadro já entregue ao driver pode terminar antes da parada. Um timeout de três segundos no driver bloqueia novos envios até reiniciar, preservando o buffer que o driver pode ainda estar usando.

Os erros e o estado da ponte ficam nos logs USB com prefixo `JPBRIDGE`. Mensagens de texto comuns continuam sendo tratadas pelo Meshtastic. O módulo não configura GPS, Wi-Fi, Bluetooth, canais ou potência LoRa.

## Compilação reproduzível

Clone o firmware oficial na revisão indicada e aplique a camada de arquivos desta pasta.

```bash
git clone --branch v2.7.26.54e0d8d --depth 1 https://github.com/meshtastic/firmware.git meshtastic-firmware
python apply_overlay.py meshtastic-firmware
cd meshtastic-firmware
python -m pip install platformio
python -m platformio run -e m5stack-unitc6l-jackpot
```

O alvo comum `m5stack-unitc6l` continua sem a ponte. A camada é restrita à revisão indicada e pode ser aplicada novamente ao mesmo checkout.

## Testes sem hardware

O teste C++ usa o pacote real recebido no primeiro ensaio de Meshtastic e verifica parsing, limites, overflow, autorização, validade e um quadro Carmanah de referência. Pode ser compilado com AddressSanitizer e UndefinedBehaviorSanitizer.

```bash
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Ioverlay/src/modules tests/protocol_test.cpp -o protocol_test
./protocol_test
python -m pytest tests/test_sender_panel.py tests/test_flash_package.py -q
```

Os testes Python verificam que o relatório corresponde ao destinatário, remetente, sequência, valores e criptografia esperados. Uma confirmação comum de rádio não satisfaz o teste de resposta da ponte. Esses testes não substituem a validação física do painel.

Referências oficiais

- https://github.com/meshtastic/firmware/tree/v2.7.26.54e0d8d
- https://docs.m5stack.com/en/unit/Unit_C6L
- https://docs.espressif.com/projects/esp-idf/en/v5.1.3/esp32c6/api-guides/coexist.html

