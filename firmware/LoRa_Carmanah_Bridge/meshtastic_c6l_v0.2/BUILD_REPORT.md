# Verificação da ponte C6L v0.2.1

A compilação do alvo `m5stack-unitc6l-jackpot` terminou com sucesso em 12 de dezembro de 2026. A aplicação foi gerada para ESP32-C6, usando o Meshtastic 2.7.26 na revisão `54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb`.

| Item | Resultado |
|---|---|
| Compilação PlatformIO | Sucesso |
| Imagem da aplicação | 1.961.184 bytes |
| Uso estático de RAM informado pelo compilador | 105.928 de 327.680 bytes, 32,3% |
| Uso de flash informado pelo compilador | 1.911.814 de 6.553.600 bytes, 29,2% |
| Testes Python do transporte anterior e correlação por ID | 20 aprovados |
| Testes Python da resposta da ponte e do pacote de atualização | 13 aprovados |
| Teste C++ do protocolo e quadro Carmanah | Aprovado com AddressSanitizer e UndefinedBehaviorSanitizer |
| Formatação C++ | clang-format com a configuração do projeto |
| Instalação da versão 0.2 no C6L físico | Confirmada pelo display do usuário |
| Instalação da versão 0.2.1 no C6L físico | Pendente |
| Valores aplicados pelo painel físico | Pendente de teste |

O teste C++ inclui o pacote real `70/20/10` recebido no primeiro ensaio, rejeição de dados malformados, overflow, validade temporal, autorização de origem e destino e comparação com bytes de referência do quadro Carmanah. A detecção de vazamentos do sanitizer foi desativada porque o executor usa ptrace. A detecção de acesso inválido e de comportamento indefinido permaneceu ativa.

A versão 0.2 recebeu os pacotes por LoRa, mas a ponte os rejeitou com uma mensagem que agrupava formato, validade e sequência. A causa específica ainda não foi confirmada. A versão 0.2.1 separa os motivos, mantém o erro no display e envia diagnóstico criptografado ao remetente, correlacionado pelo ID do pacote. A expiração e a tolerância de relógio permanecem com os mesmos limites. Os avisos de compilação remanescentes são de depreciação e redefinições presentes nas dependências do firmware base.

A revisão automática bloqueou o uso do Trunk por tentativa de enviar telemetria ao Sentry. O processo de formatação foi concluído com o clang-format local usando `.trunk/configs/.clang-format`, sem esse envio.

O teste de hardware deve confirmar a coexistência do rádio Carmanah com o Bluetooth do C6L. Um `RADIO_TX_OK` da ponte confirma três transmissões concluídas pelo driver. A observação do display Carmanah confirma que o painel aplicou os valores.
