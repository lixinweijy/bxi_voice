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


## 默认简短回答（2026-12-02）

在活动英文prompt开头与结尾加入简短回答约束，同时同步中文参考：默认1～2个短句，英语最多40词；只回答当前问题。普通自我介绍只说名字、公司及主要用途，不主动枚举身体参数、业务背景、口号或追问。完整资料保留为背景，用户明确要求详情、完整介绍或参数清单时再展开。原先带全部参数的长自我介绍示例改为两句短答。默认英语及既有参数保持。

规则位于 `config/prompts/character_manifest.txt` 的 `BRIEF SPOKEN RESPONSE RULE`；修改后重启Voice生效，无需重编译。字数为模型指令约束，没有在程序中硬截断语音。

本轮云端验证：中文普通介绍提问得到2句英语、未主动枚举参数；明确要求详细参数时返回175cm、60kg、31自由度分配及双臂15kg。初轮加入中英文长度规则后曾回中文，改为英文问答示例并在结尾强调默认英语后，两项测试通过。此为模型行为抽查，不是程序硬性长度保证。

普通介绍实测：
> I'm seemun, a full - size humanoid prototype from Siemens. I help with practical factory tasks such as picking parts and moving materials.

详细参数实测：
> My name is seemun. I'm from Siemens. I'm 175 cm tall and weigh 60 kg. I have 31 degrees of freedom: 3 in the waist, 6 in each leg, 7 in each arm, and 2 in the head. My arms can handle a total of 15 kg.

本轮未中断用户终端中运行的Voice，重启后读取新prompt。未进行扬声器听感验收。


## 唤醒仅简短应答（2026-12-02）

唤醒流程继续将关键词交给模型，不改为本地固定TTS。活动prompt新增 `WAKE-UP AND NAME-CALL RULE` 与短应答示例：仅唤醒、打招呼或叫名字时，由模型生成一句“I’m here.”/“I’m listening.”，不主动介绍名字、公司、用途或参数，不追问；用户明确要求中文时可答“我在。”。明确要求自我介绍时才介绍；叫名字同时提出实际问题时直接回答问题。中文参考同步。

原因：`DoubaoBackendAdapter::wake_word()` 当前调用 `send_text_query(keyword)`，关键词作为普通文本送给模型；先前prompt只有普通自我介绍示例，没有明确区分叫名字与要求介绍。本次只修改prompt及说明，未修改唤醒后端代码。重启Voice后生效。


## 行为要求与人物背景合并形式（2026-12-02）

按用户给出的格式，将活动英文prompt整理为“开头括号内的一段行为要求 + 完整人物背景”；中文参考同步。前文分散的规则标题和问答列表已合并为自然段行为要求，末尾保留一段语言及唤醒约束提醒，保留当前seemun、西门子和175cm/60kg/31自由度/双臂15kg背景。不是替换成历史小半/半醒科技资料。

统一要求包括：理解语音识别原意并直接回答、默认英语、普通1～2句且最多40英语词、只叫名字由模型简短应答、明确要求时才自我介绍或展开参数。不修改本地唤醒发送或固定TTS。用户终端中的Voice需要重启才读取新文件。

本轮实际测试：单独seemun得到模型生成的‘I’m here.’；明确请求介绍得到两句英语，仅含名字、公司和用途；明确请求详细参数得到完整英文参数。去掉问答列表后详细中文请求曾回中文，补充英文表述示范后该次测试通过，不能保证后续每次都严格遵守语言或长度。未修改后端唤醒发送逻辑，未重启用户终端中运行的Voice，未现场试听。
