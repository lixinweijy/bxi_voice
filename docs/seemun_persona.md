# seemun 人物提示词与默认英语

人物提示词存放在 UTF-8 文本 `config/prompts/character_manifest.txt`。正文为用户提供的西门子工业级人形机器人设定的忠实英文译版；中文原文保存在同目录 `character_manifest.zh-CN.txt`。开头和结尾添加默认英语规则：问候、介绍、回复默认使用英语，即使输入是中文；用户明确要求其他语言时再切换。名字 seemun 读作 see moon。

`config/doubao.json` 的 `session.dialog` 使用相对当前配置目录的文件路径：

```json
"character_manifest_file": "prompts/character_manifest.txt"
```

不要同时设置 inline `character_manifest`。程序加载配置时读取文本并发送给语音后端；修改该文本后重启 Voice 即可，不需要重新编译。支持 `--session` 覆盖，文件路径相对于所选 session 文件目录。

```bash
cd ~/bxi_ws/bxi_voice
./bin/bxi-voice
```

先停止已有实例，避免重复占用声卡。默认英语是大模型对话指令，不是把音色或唤醒模型切换为另一套配置；英文唤醒词 SEE MOON 及本地三声温度蜂鸣保持独立。

实际语言测试：以中文提问「请用一句话介绍你的名字和所属公司」，模型回复「My name is seemun, an industrial-grade intelligent humanoid robot from Siemens.」。这验证了该次中文输入下的默认英文输出；不等同于所有对话轮次或英语音色发音都已验收。
