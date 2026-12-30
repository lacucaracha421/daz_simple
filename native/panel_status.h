#pragma once
#include <map>
#include <string>
inline
void showStatus(const std::string& msg){
    static const std::map<std::string,const wchar_t*> messages={
        {"ok",L"준비 완료  ·  슬라이더를 끌어 자세 조절"},
        {"rest",L"중립 자세"},{"relax",L"편안한 자세"},{"hello",L"인사 자세"},{"look",L"옆을 보는 자세"},
        {"set",L"조절 완료  ·  두 번 클릭하면 해당 관절 초기화"},
        {"saved",L"포즈 저장 완료  ·  조절값 12개"},
        {"load",L"최근 저장한 포즈 적용"},{"undo",L"직전 포즈 복원"},
        {"frame",L"전신 보기  ·  휠로 확대 및 축소"},{"face",L"얼굴 보기  ·  휠로 확대 및 축소"},
        {"empty",L"되돌릴 포즈 없음"},{"nosave",L"저장된 포즈 없음"},{"ioerror",L"포즈 저장 실패"},
        {"camera",L"원근 보기에서만 전환 가능"},{"missing",L"타샤 모델을 다시 열어야 합니다"},
        {"normal",L"DAZ 패널 표시  ·  다시 누르면 간편 화면"},
        {"compact",L"간편 화면  ·  DAZ 패널 숨김"}
    };
    auto it=messages.find(msg);
    PosePanelStatus(it==messages.end()?L"요청을 적용하지 못했습니다":it->second);
}
