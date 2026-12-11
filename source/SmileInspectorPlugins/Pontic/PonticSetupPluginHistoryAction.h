#pragma once

class PonticSetupPlugin;

class AddPontic : public MR::HistoryAction
{
public:
    AddPontic( std::shared_ptr<DataModel::Pontic> pontic, PonticSetupPlugin& plugin );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::shared_ptr<DataModel::Pontic> pontic_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    PonticSetupPlugin& plugin_;
};

class RemovePontic : public MR::HistoryAction
{
public:
    RemovePontic( std::shared_ptr<DataModel::Pontic> pontic, PonticSetupPlugin& plugin );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::shared_ptr<DataModel::Pontic> pontic_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    PonticSetupPlugin& plugin_;
    bool wasSelected_ = false;
};
