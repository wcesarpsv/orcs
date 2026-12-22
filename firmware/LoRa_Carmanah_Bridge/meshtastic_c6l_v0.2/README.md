# Atualizacao do publicador v0.2.4

O notebook agora tenta enviar jackpots sem aguardar uma nova confirmacao de hora. O servico de sincronizacao roda em paralelo. Nao e necessario regravar o C6L; seu firmware v0.2.3 e a retencao de seis horas permanecem compativeis. Consulte [instrucoes do publicador](docs/LEIA_PUBLICADOR_v024.txt) e [detalhes/testes](docs/PUBLICADOR_v024.md).

---

# C6L Meshtastic Jackpot v0.2.3

O C6L retransmite os ultimos valores aceitos ao painel por ate **6 horas desde o recebimento**. Cada nova mensagem valida renova esse prazo, inclusive se os valores forem iguais. Depois de 6 horas sem atualizacao, `STALE STOP` impede novas transmissoes locais; isso nao envia comando para limpar o display do painel.

A validade de transporte continua separada: no recebimento, GEN/EXP devem estar dentro dos limites anteriores (ate 5 minutos), a origem/chave PKI deve ser a autorizada e SEQ deve ser nova. Pacotes recusados nao prolongam as 6 horas. A contagem local usa millis com comparacao segura no rollover, independente de correcoes UTC. Cada rodada retém seu proprio instante de recebimento para impedir que uma atualizacao prolongue a vida de uma rodada antiga.

A ponte continua enviando uma rodada a cada 5 segundos, com pelo menos 1,5 segundo entre os tres valores. O publicador ainda busca/envia a cada 4 minutos; intervalos de frota de 15/30/60 minutos nao fazem parte desta atualizacao.

## Instalacao

Veja `LEIA_PRIMEIRO.txt`. Extraia em pasta nova, execute `atualizar_c6l.cmd` com o C6L no USB (normalmente COM36) e use `iniciar_loop.cmd` para manter o notebook conectado ao Heltec TH01 (`192.168.2.81`). A gravacao em `0x10000` atualiza somente a aplicacao e preserva NVS, nomes, canais e chaves. O publicador da v0.2.2 tambem e compativel.

A sincronizacao automatica por Meshtastic permanece ativa. Apos reiniciar, o C6L solicita a hora e espera um jackpot novo. Os valores antigos nao sao restaurados da flash para iniciar outro prazo de 6 horas. O C6L remoto precisa apenas de alimentacao e comunicacao LoRa bidirecional com TH01. O notebook deve ficar acordado, com hora correta e acesso a API.

Este firmware continua especifico para TH01 `!92560428` e TM01 `!f115b064`; ainda nao e a versao universal para varias unidades.

## Compilacao e testes

Base Meshtastic 2.7.26, commit `54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb`.

```bash
python3 apply_overlay.py /caminho/meshtastic-firmware
PLATFORMIO_SETTING_ENABLE_TELEMETRY=no pio run -d /caminho/meshtastic-firmware -e m5stack-unitc6l-jackpot
bash run_checks.sh
```

Consulte `BUILD_REPORT.md` e `manifest.json` para verificacao da compilacao e hash da aplicacao. A verificacao da imagem sem conectar dispositivo e `python3 flash_c6l.py --port TEST --verify-only`.

`RADIO_TX_OK` confirma os callbacks do driver para os tres quadros. Confira os numeros no painel fisico para validar a aplicacao dos valores.
