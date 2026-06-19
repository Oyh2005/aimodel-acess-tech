#include "../include/QianwenProvider.h"
#include "../include/util/myLog.h"
#include <cstdint>
#include <jsoncpp/json/json.h>
#include <httplib.h>
#include <jsoncpp/json/reader.h>
#include <jsoncpp/json/value.h>
#include <sstream>


namespace ai_chat_sdk{

// 初始化模型
bool QianwenProvider::initModel(const std::map<std::string, std::string>& modelConfig){
    // 初始化API Key
    auto it = modelConfig.find("api_key");
    if(it == modelConfig.end()){
        ERR("QianwenProvider initModel api_key not found");
        return false;
    }else{
        _apiKey = it->second;
    }

    // 初始化Base URL
    it = modelConfig.find("endpoint");
    if(it == modelConfig.end()){
        _endpoint = "https://api.fe8.cn";
    }else{
        _endpoint = it->second;
    }
    
    _isAvailable = true;
    INFO("QianwenProvider initModel success, endpoint: {}", _endpoint);
    return true;
}

// 检测模型是否可用
bool QianwenProvider::isAvailable() const{
    return _isAvailable;
}

// 获取模型名称
std::string QianwenProvider::getModelName() const{
    return "qwen-turbo";
}

// 获取模型描述
std::string QianwenProvider::getModelDesc() const{
    return "阿里巴巴集团旗下的通义实验室自主研发的超大规模语言模型";
}

// 发送消息 - 全量返回
std::string QianwenProvider::sendMessage(const std::vector<Message>& messages, const std::map<std::string, std::string>& requestParam){
    // 1. 检测模型是否可用
    if(!isAvailable()){
        ERR("QianwenProvider sendMessage model not available");
        return "";
    }

    // 2. 构造请求参数：模型名称、消息列表、温度值、maxtoen数、是否开启流式响应(默认未开启)
    double temperature = 0.7;
    int maxOutputTokens = 2048;
    if(requestParam.find("temperature") != requestParam.end()){
        temperature = std::stod(requestParam.at("temperature"));
    }
    if(requestParam.find("max_output_tokens") != requestParam.end()){
        maxOutputTokens = std::stoi(requestParam.at("max_output_tokens"));
    }

    // 构建消息列表
    Json::Value messagesArray(Json::arrayValue);
    for(const auto& msg : messages){
        Json::Value messageJson(Json::objectValue);
        messageJson["role"] = msg._role;
        messageJson["content"] = msg._content;
        messagesArray.append(messageJson);
    }

    Json::Value requestBody;
    requestBody["model"] = getModelName();
    requestBody["messages"] = messagesArray;
    requestBody["temperature"] =temperature;
    //requestBody["max_output_tokens"] = maxOutputTokens;

    // 3. 序列化
    Json::StreamWriterBuilder writerBuilder;
    writerBuilder["indentation"] = "";
    std::string requestBodyStr = Json::writeString(writerBuilder, requestBody);

    // 4. 创建HTTP客户端
    httplib::Client client(_endpoint.c_str());
    client.set_connection_timeout(30, 0);
    client.set_read_timeout(60, 0);
    //client.set_proxy("127.0.0.1", 7890);

    // 设置请求头参数
    httplib::Headers headers = {
        {"Authorization", "Bearer " + _apiKey}
        //{"Content-Type", "application/json"}
    };

    // 5. 发送POST请求
    auto response = client.Post("/v1/chat/completions", headers, requestBodyStr, "application/json");
    if(!response){
        ERR("QianwenProvider sendMessage POST request failed, error: {}", std::to_string(response.error()));
        return "";
    }

    // 6. 检测响应是否成功
    if(response->status != 200){
        ERR("QianwenProvider sendMessage POST request failed, status: {}", response->status);
        return "";
    }

    INFO("QianwenProvider API reponse body : {}", response->body);

    // 7. 对模型返回结构进行序列化
    Json::CharReaderBuilder reader;
    std::istringstream responseStream(response->body);
    std::string errorJson;
    Json::Value responseJson;
    if(!Json::parseFromStream(reader, responseStream, &responseJson, &errorJson)){
        ERR("QianwenProvider sendMessage parse response body failed");
        return "";
    }

    // 8. 从响应体中提取模型返回的消息内容
    if(responseJson.isMember("output") && responseJson["output"].isArray() && !responseJson["output"].empty()){
        // 模型的回复刚好是output数组的第0个元素
        auto output = responseJson["output"][0];
        if(output.isMember("content") && output["content"].isArray() && !output["content"].empty() && output["content"][0].isMember("text")){
            std::string replyString = output["content"][0]["text"].asString();
            INFO("QianwenProvider sendMessage replyString: {}", replyString);
            return replyString;
        }
    }

    // 9. 处理模型返回结构异常情况
    ERR("QianwenProvider sendMessage parse response body failed, errorJson: {}", errorJson);
    return "";
}

// 发送消息 - 增量返回 - 流式响应
std::string QianwenProvider::sendMessageStream(const std::vector<Message>& messages, 
                                              const std::map<std::string, std::string>& requestParam,
                                              std::function<void(const std::string&, bool)> callback){
    // 检测模型是否可用
    if(!isAvailable()){
        ERR("QianwenProvider sendMessageStream model not available");
        return "";
    }

    // 构造请求参数
    double temperature = 0.7;
    int maxOutputTokens = 2048;
    if(requestParam.find("temperature") != requestParam.end()){
        temperature = std::stod(requestParam.at("temperature"));
    }
    if(requestParam.find("max_output_tokens") != requestParam.end()){
        maxOutputTokens = std::stoi(requestParam.at("max_output_tokens"));
    }

    // 构建消息列表
    Json::Value messagesArray(Json::arrayValue);
    for(const auto& msg : messages){
        Json::Value messageJson(Json::objectValue);
        messageJson["role"] = msg._role;
        messageJson["content"] = msg._content;
        messagesArray.append(messageJson);
    }

    // 构建请求体
    Json::Value requestBody;
    requestBody["model"] = getModelName();
    requestBody["messages"] = messagesArray;
    //requestBody["temperature"] =temperature;
    //requestBody["max_output_tokens"] = maxOutputTokens;
    requestBody["stream"] = true;

    // 3. 序列化
    Json::StreamWriterBuilder writerBuilder;
    writerBuilder["indentation"] = "";
    std::string requestBodyStr = Json::writeString(writerBuilder, requestBody);

    // 4. 创建HTTP客户端
    httplib::Client client(_endpoint.c_str());
    client.set_connection_timeout(60, 0);
    client.set_read_timeout(300, 0);
    //client.set_proxy("127.0.0.1", 7890);

    // 设置请求头参数
    httplib::Headers headers = {
        {"Authorization", "Bearer " + _apiKey},
        {"Content-Type", "application/json"},
        {"Accept", "text/event-stream"},
    };

    // 流式处理相关变量
    std::string buffer;
    bool gotError = false;
    std::string errorMsg;
    int statusCode = 0;
    bool streamFinish = false;   // false 表示流式响应未结束
    std::string fullResponse;    // 累积完整的数据

    // 创建请求对象
    httplib::Request request;
    request.method = "POST";
    request.path = "/v1/chat/completions";
    request.body = requestBodyStr;
    request.headers = headers;

    // 设置相应处理器
    request.response_handler = [&](const httplib::Response& res){
        statusCode = res.status;
        if(statusCode != 200){
            gotError = true;
            errorMsg = "QianwenProvider sendMessageStream POST request failed, status: " + std::to_string(statusCode);
            return false;    // 终止请求
        }
        return true;   // 继续接收后续数据
    };

    // 设置内容接收处理器
    request.content_receiver = [&](const char* data, size_t dataLength, size_t offset, size_t totalLength){
        // 如果HTTP请求失败，不用继续接收后续数据
        if(gotError){
            return false;    // 终止接收后续数据
        }

        buffer.append(data, dataLength);

        INFO("QianwenProvider sendMessageStream received data: {}", buffer);

        // 检查是否收到了完整的事件流数据
        size_t pos = 0;
        while((pos = buffer.find("\n\n", pos)) != std::string::npos)
        {
            std::string event = buffer.substr(0, pos);
            INFO("QianwenProvider sendMessageStream event: {}", event);
            buffer.erase(0, pos + 2);   // 移除已处理的数据

            // 解析事件类型和具体数据的位置
            std::istringstream eventStram(event);
            std::string eventData;
            std::string line;
            while(std::getline(eventStram, line)){
                if(line.empty()){
                    continue;
                }
                if(line.compare(0, 5, "data:") == 0){
                    eventData = line.substr(6);
                }
            }
            //INFO("QianwenProvider sendMessageStream eventData: {}", eventData);
            // 检测是否为结束标记
            if(eventData.find("[DONE]") != std::string::npos)
            {
                INFO("QianwenProvider sendMessageStream eventData: {}", eventData);
                callback("", true);
                streamFinish = true;
                return true;
            }

            // 对模型返回的结果进行序列化
            Json::Value chunk;
            Json::CharReaderBuilder reader;
            std::string errs;
            std::istringstream eventDataStream(eventData);
            if(!Json::parseFromStream(reader, eventDataStream, &chunk, &errs)){
                ERR("QianwenProvider sendMessageStream parse response body failed, error: {}", errs);
                continue;
            }

            // 按照事件类型进行数据分析
            if(chunk.isMember("choices") &&
                chunk["choices"].isArray() &&
                !chunk["choices"].empty() &&
                chunk["choices"][0].isMember("delta") &&
                chunk["choices"][0]["delta"].isObject() &&
                chunk["choices"][0]["delta"].isMember("content")){
                std::string delta = chunk["choices"][0]["delta"]["content"].asString(); 
                callback(delta, false);
                fullResponse += delta;
            }
        }
        
        if (!buffer.empty()) {
            std::string remaining = buffer;
            std::string eventData;
            std::istringstream eventStream(remaining);
            std::string line;
            while (std::getline(eventStream, line)) {
                if (line.compare(0, 5, "data:") == 0) {
                    eventData = line.substr(6);
                }
            }

            if (eventData.find("[DONE]") != std::string::npos) {
                INFO("QianwenProvider sendMessageStream [DONE] detected in remaining data!");
                callback("", true);
                streamFinish = true;
                buffer.clear();
                return true;
            }
        }

        return true;   // 继续接收后续数据
    };

    httplib::Response response;
    bool result = client.send(request, response); 
    if(!result){
        ERR("QianwenProvider sendMessageStream POST request failed, error: request failed");
        return "";
    }

    // 确保流式操作正确结束
    if(!streamFinish){
        WARN("stream ended without response.completed");
        callback("", true);
        return "";
    }
    return fullResponse;
}

}// end ai_chat_sdk
