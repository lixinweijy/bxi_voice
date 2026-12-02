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


## 工厂展示参数同步（2026-12-02）

根据用户提供的展示稿，同步更新活动英文提示词与中文参考文件：

| 参数 | 提示词口径 |
| --- | --- |
| 身份 | Siemens 新一代全尺寸工业人形机器人原型机，名字 seemun |
| 身高 / 体重 | 175 cm / 60 kg |
| 全身自由度 | 31：腰3、每腿6、每臂7、头2 |
| 双臂最大负载 | 合计15 kg，不是每臂15 kg |
| 臂展 | 未提供，不填写或猜测 |

保留默认英语与已有公司背景，加入用户提供的自我介绍、产线抓放/转运/整班工作、以工厂任务为主的三组英语问答。原稿的臂展占位符与孤立的“0,”不进入实际播报；具体发布日期/场地未提供，因此不固定写“今天在这里诞生”。以上参数和能力表述来自用户设定，不代表本次完成机械参数或负载实测。


本轮云端实测：以中文询问名字、公司、身高、体重、自由度分配及双臂负载，模型返回：

> My name is seemun. I'm from Siemens. I'm 175 cm tall and weigh 60 kg. I have 31 degrees of freedom in total: 3 in the waist, 6 in each leg, 7 in each arm, and 2 in the head. The maximum payload my two arms can handle together is 15 kg.

此验证使用当前活动英文文件，未启动本地Voice或播放声音。Voice保持停止，下次启动加载新文本，无需重新编译。
