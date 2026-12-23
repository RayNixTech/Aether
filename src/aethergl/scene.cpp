#include "scene.hpp"
#include "renderer.hpp"
#include "render_queue.hpp"

#include <algorithm>
#include <stdexcept>

namespace aethergl {

Mat4 Node::localMatrix() const {
    return aether::translation(position)*aether::rotationZ(rotation.z)*aether::rotationY(rotation.y)*aether::rotationX(rotation.x)*aether::scaling(scale);
}
Mat4 Node::worldMatrix() const { if(auto p=parent.lock())return p->worldMatrix()*localMatrix();return localMatrix(); }
std::shared_ptr<Node> Node::add(std::shared_ptr<Node> child) {
    if(!child||child.get()==this)throw std::invalid_argument("invalid scene child");
    for(auto p=shared_from_this();p;p=p->parent.lock())if(p==child)throw std::invalid_argument("scene graph cycle");
    if(auto old=child->parent.lock())old->remove(child);
    child->parent=shared_from_this();children.push_back(child);return child;
}
void Node::remove(const std::shared_ptr<Node>& child) {
    auto it=std::find(children.begin(),children.end(),child);if(it==children.end())return;
    (*it)->parent.reset();children.erase(it);
}
std::shared_ptr<Node> Scene::add(std::shared_ptr<Node> node) {
    if(!node)throw std::invalid_argument("cannot add null scene node");
    if(auto parent=node->parent.lock())parent->remove(node);
    if(std::find(roots.begin(),roots.end(),node)==roots.end())roots.push_back(node);
    return node;
}
void Scene::enqueue(RenderQueue& queue,bool wireframe,Color wireColor) const {
    std::vector<std::shared_ptr<Node>> stack(roots.rbegin(),roots.rend());
    while(!stack.empty()) {
        auto node=stack.back();stack.pop_back();
        if(node->mesh) {
            std::shared_ptr<const Material> material;
            if(node->material)material=std::make_shared<Material>(*node->material);
            queue.submit(node->mesh,node->worldMatrix(),std::move(material),wireframe,
                         wireColor,node->shader);
        }
        for(auto it=node->children.rbegin();it!=node->children.rend();++it)stack.push_back(*it);
    }
}
void Scene::render(Renderer& renderer,const Camera& camera,const std::vector<PointLight>& lights,
                   const Fog* fog,bool wireframe,const std::vector<SpotLight>& spotLights,
                   const std::vector<DirectionalLight>& directionalLights) const {
    RenderQueue queue;
    enqueue(queue,wireframe,{20,24,36,255});
    queue.execute(renderer,camera,lights,fog,spotLights,directionalLights);
}


} // namespace aethergl
